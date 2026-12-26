//! The syntax tree comes from Ladybird LibJS's full parse. VibeOS interprets
//! a subset in the disposable user task. There are no host objects for file
//! access, navigation, sockets, timers, eval or dynamic script loading.
use super::*;
use crate::token::TagId;
use alloc::rc::Rc;
use vibe_js::{columns::tag, token::T};

// A single budget also covers event replay. The kernel's independent process
// deadline still applies to parsing and the remainder of the document work.
const MAX_DEPTH: u8 = 48;
const MAX_SOURCE: usize = 32 * 1024;
const MAX_TEXT: usize = 16 * 1024;
const MAX_STEPS: usize = 24_000;
const MAX_WRITES: usize = 512;
const MAX_LIST: usize = 256;

#[derive(Clone)]
enum Value {
    Undefined,
    Null,
    Bool(bool),
    Number(f64),
    Text(Rc<str>),
    Window,
    Document,
    Console,
    Object(usize),
    Array(usize),
    Node(TreeNode),
    Style(TreeNode),
    Classes(TreeNode),
    Event(TreeNode),
    Function(Rc<Code>, u32, usize),
}
use Value::{Bool, Null, Number, Text, Undefined};

enum Stop {
    Unsupported,
    Return(Value),
    Break,
    Continue,
}
use Stop::Unsupported;
type Eval<T = Value> = Result<T, Stop>;

impl Value {
    fn text(s: &str) -> Self {
        Text(Rc::from(s))
    }
    fn truthy(&self) -> bool {
        match self {
            Null | Undefined => false,
            Bool(b) => *b,
            Number(n) => *n != 0.0 && !n.is_nan(),
            Text(s) => !s.is_empty(),
            _ => true,
        }
    }
    fn number(&self) -> f64 {
        match self {
            Null => 0.0,
            Bool(b) => u8::from(*b) as f64,
            Number(n) => *n,
            Text(s) if s.trim().is_empty() => 0.0,
            Text(s) => s.trim().parse().unwrap_or(f64::NAN),
            _ => f64::NAN,
        }
    }
    fn string(&self) -> String {
        match self {
            Undefined => "undefined".into(),
            Null => "null".into(),
            Bool(b) => b.to_string(),
            Number(n) if *n == 0.0 => "0".into(),
            Number(n) if n.is_infinite() => if n.is_sign_positive() {
                "Infinity"
            } else {
                "-Infinity"
            }
            .into(),
            Number(n) => n.to_string(),
            Text(s) => s.to_string(),
            Value::Window => "[object Window]".into(),
            Value::Document => "[object HTMLDocument]".into(),
            _ => "[object Object]".into(),
        }
    }
    fn equal(&self, other: &Self, strict: bool) -> bool {
        match (self, other) {
            (Null, Null)
            | (Undefined, Undefined)
            | (Value::Window, Value::Window)
            | (Value::Document, Value::Document)
            | (Value::Console, Value::Console) => true,
            (Value::Node(a), Value::Node(b))
            | (Value::Style(a), Value::Style(b))
            | (Value::Classes(a), Value::Classes(b)) => a == b,
            (Value::Object(a), Value::Object(b)) | (Value::Array(a), Value::Array(b)) => a == b,
            (Value::Function(p, a, x), Value::Function(q, b, y)) => {
                Rc::ptr_eq(p, q) && a == b && x == y
            }
            (Bool(a), Bool(b)) => a == b,
            (Number(a), Number(b)) => a == b,
            (Text(a), Text(b)) => a == b,
            (Null, Undefined) | (Undefined, Null) => !strict,
            (Null | Undefined, _) | (_, Null | Undefined) => false,
            _ => !strict && self.number() == other.number(),
        }
    }
}

// Function bodies and literals can outlive the parser's work zone when a
// subsequent script or a click invokes a closure. Keep only plain data.
struct Row {
    tag: u8,
    a: u32,
    b: u32,
    literal: Value,
}
struct Code {
    root: u32,
    rows: Vec<Row>,
    extra: Vec<u32>,
}
impl Code {
    fn parse(source: &str) -> Option<Rc<Self>> {
        vibe_js::parse(source, |program| {
            let tree = program.tree;
            let mut rows = Vec::with_capacity(tree.ast.tag.len());
            for i in 0..tree.ast.tag.len() as u32 {
                let (kind, a, b) = (tree.tag(i), tree.a(i), tree.b(i));
                let literal = match kind {
                    tag::IDENT | tag::SHORTHAND => Text(program.name(a).into()),
                    tag::MEMBER | tag::OPT_MEMBER | tag::FUNCTION_DECL => {
                        Text(program.name(b).into())
                    }
                    tag::STR | tag::TEMPLATE_CHUNK => Text(program.string(i).into()),
                    tag::NUM => Number(program.number(i)),
                    _ => Undefined,
                };
                rows.push(Row {
                    tag: kind,
                    a,
                    b,
                    literal,
                });
            }
            Rc::new(Self {
                root: tree.root,
                rows,
                extra: tree.ast.extra.to_vec(),
            })
        })
    }
    fn row(&self, i: u32) -> &Row {
        &self.rows[i as usize]
    }
    fn extra(&self, i: u32) -> u32 {
        self.extra[i as usize]
    }
    fn list(&self, i: u32) -> &[u32] {
        let start = i as usize + 1;
        &self.extra[start..start + self.extra(i) as usize]
    }
}
impl Row {
    fn name(&self) -> Eval<Rc<str>> {
        if let Text(s) = &self.literal {
            Ok(s.clone())
        } else {
            Err(Unsupported)
        }
    }
}

struct Scope {
    parent: Option<usize>,
    vars: Vec<(Rc<str>, Value, bool)>,
}
struct Listener {
    target: TreeNode,
    event: Rc<str>,
    function: Value,
    property: bool,
}

struct Engine<'a> {
    doc: &'a mut Document,
    scopes: Vec<Scope>,
    // Indices keep cyclic references inside the render pass. The whole
    // arena, including unreachable objects, is dropped on exit.
    objects: Vec<Vec<(Rc<str>, Value)>>,
    arrays: Vec<Vec<Value>>,
    cells: usize,
    scope: usize,
    this: Value,
    listeners: Vec<Listener>,
    steps: usize,
    depth: u8,
    writes: usize,
    source_bytes: usize,
    source_count: usize,
    text_bytes: usize,
}

enum Ref {
    Binding(Rc<str>),
    Property(Value, Rc<str>),
}

impl Engine<'_> {
    fn charge(&mut self, steps: usize) -> Eval<()> {
        self.steps = self.steps.checked_sub(steps).ok_or(Unsupported)?;
        Ok(())
    }

    fn write(&mut self, len: usize) -> Eval<()> {
        if len > MAX_TEXT {
            return Err(Unsupported);
        }
        self.writes = self.writes.checked_sub(1).ok_or(Unsupported)?;
        self.text_bytes = self.text_bytes.checked_sub(len).ok_or(Unsupported)?;
        Ok(())
    }

    fn bind(&mut self, name: Rc<str>, value: Value, readonly: bool) -> Eval<()> {
        let vars = &mut self.scopes[self.scope].vars;
        if let Some(binding) = vars.iter_mut().rev().find(|b| b.0 == name) {
            if binding.2 {
                return Err(Unsupported);
            }
            binding.1 = value;
        } else {
            if vars.len() >= 128 {
                return Err(Unsupported);
            }
            vars.push((name, value, readonly));
        }
        Ok(())
    }

    fn reserve_cells(&mut self, count: usize) -> Eval<()> {
        self.cells = self.cells.checked_sub(count).ok_or(Unsupported)?;
        Ok(())
    }

    fn array(&mut self, items: Vec<Value>) -> Eval {
        if items.len() > MAX_LIST {
            return Err(Unsupported);
        }
        self.reserve_cells(items.len() + 1)?;
        self.arrays.push(items);
        Ok(Value::Array(self.arrays.len() - 1))
    }

    fn object(&mut self, code: &Rc<Code>, list: u32) -> Eval {
        self.reserve_cells(1)?;
        let id = self.objects.len();
        self.objects.push(Vec::new());
        for &member in code.list(list) {
            let field = code.row(member);
            let name = match field.tag {
                tag::SHORTHAND => field.name()?.to_string(),
                tag::PROPERTY | tag::METHOD => code.row(field.a).literal.string(),
                tag::COMPUTED_PROPERTY | tag::COMPUTED_METHOD => self.eval(code, field.a)?.string(),
                _ => return Err(Unsupported),
            };
            let value = self.eval(code, field.b)?;
            self.set(Value::Object(id), &name, &value)?;
        }
        Ok(Value::Object(id))
    }

    fn binding(&self, name: &str) -> Option<(usize, usize)> {
        let mut scope = Some(self.scope);
        while let Some(i) = scope {
            if let Some(index) = self.scopes[i]
                .vars
                .iter()
                .rposition(|b| b.0.as_ref() == name)
            {
                return Some((i, index));
            }
            scope = self.scopes[i].parent;
        }
        None
    }

    fn lookup(&self, name: &str) -> Value {
        if let Some((i, index)) = self.binding(name) {
            return self.scopes[i].vars[index].1.clone();
        }
        match name {
            "document" => Value::Document,
            "window" | "globalThis" | "self" => Value::Window,
            "console" => Value::Console,
            "NaN" => Number(f64::NAN),
            "Infinity" => Number(f64::INFINITY),
            _ => Undefined,
        }
    }

    fn reference(&mut self, code: &Rc<Code>, i: u32) -> Eval<Ref> {
        let row = code.row(i);
        match row.tag {
            tag::IDENT => Ok(Ref::Binding(row.name()?)),
            tag::MEMBER | tag::OPT_MEMBER => {
                Ok(Ref::Property(self.eval(code, row.a)?, row.name()?))
            }
            tag::INDEX | tag::OPT_INDEX => Ok(Ref::Property(
                self.eval(code, row.a)?,
                self.eval(code, row.b)?.string().into(),
            )),
            _ => Err(Unsupported),
        }
    }

    fn read(&mut self, r: &Ref) -> Eval {
        match r {
            Ref::Binding(name) => Ok(self.lookup(name)),
            Ref::Property(base, key) => self.get(base, key),
        }
    }

    fn assign(&mut self, r: Ref, value: Value) -> Eval {
        match r {
            Ref::Property(Value::Window, name) if matches!(name.as_ref(), "onclick" | "onload") => {
                self.set(Value::Window, &name, &value)?
            }
            Ref::Binding(name) | Ref::Property(Value::Window, name) => {
                if let Some((i, index)) = self.binding(&name) {
                    let binding = &mut self.scopes[i].vars[index];
                    if binding.2 {
                        return Err(Unsupported);
                    }
                    binding.1 = value.clone();
                } else {
                    self.bind(name, value.clone(), false)?;
                }
            }
            Ref::Property(base, key) => self.set(base, &key, &value)?,
        }
        Ok(value)
    }

    fn call_function(&mut self, fun: Value, this: Value, args: &[Value]) -> Eval {
        let Value::Function(code, id, closure) = fun else {
            return Err(Unsupported);
        };
        let extra = code.row(id).a;
        if extra == 0 || self.scopes.len() >= 512 {
            return Err(Unsupported);
        }
        let previous = self.scope;
        let old_this = core::mem::replace(&mut self.this, this);
        self.scope = self.scopes.len();
        self.scopes.push(Scope {
            parent: Some(closure),
            vars: Vec::new(),
        });
        let result = (|| {
            for (index, &parameter) in code.list(code.extra(extra)).iter().enumerate() {
                let name = code.row(parameter).name()?;
                self.bind(name, args.get(index).cloned().unwrap_or(Undefined), false)?;
            }
            let body = code.extra(extra + 1);
            if code.extra(extra + 3) != 0 {
                self.eval(&code, body)
            } else {
                self.statements(&code, body)?;
                Ok(Undefined)
            }
        })();
        self.scope = previous;
        self.this = old_this;
        match result {
            Err(Stop::Return(v)) => Ok(v),
            other => other,
        }
    }

    fn statements(&mut self, code: &Rc<Code>, list: u32) -> Eval {
        for &i in code.list(list) {
            let row = code.row(i);
            if row.tag == tag::FUNCTION_DECL {
                self.bind(
                    row.name()?,
                    Value::Function(code.clone(), row.a, self.scope),
                    false,
                )?;
            }
        }
        let mut result = Undefined;
        for &i in code.list(list) {
            result = self.eval(code, i)?;
        }
        Ok(result)
    }

    fn eval(&mut self, code: &Rc<Code>, i: u32) -> Eval {
        self.charge(1)?;
        if self.depth >= MAX_DEPTH {
            return Err(Unsupported);
        }
        self.depth += 1;
        let result = self.expression(code, i);
        self.depth -= 1;
        // Long strings cost work even when the AST is small. This also
        // bounds generated text retained by loops, closures and arrays.
        if let Ok(Text(s)) = &result {
            if s.len() > MAX_TEXT {
                return Err(Unsupported);
            }
            self.charge(s.len() / 64)?;
        }
        result
    }

    fn expression(&mut self, code: &Rc<Code>, i: u32) -> Eval {
        let row = code.row(i);
        let (a, b) = (row.a, row.b);
        match row.tag {
            tag::PROGRAM | tag::BLOCK => self.statements(code, a),
            tag::EMPTY | tag::FUNCTION_DECL | tag::DEBUGGER => Ok(Undefined),
            tag::INVALID if i == 0 => Ok(Undefined),
            tag::PAREN | tag::EXPR_STMT | tag::SCOPED | tag::CHAIN => self.eval(code, a),
            tag::TRUE | tag::FALSE => Ok(Bool(row.tag == tag::TRUE)),
            tag::NULL => Ok(Null),
            tag::THIS => Ok(self.this.clone()),
            tag::NUM | tag::STR | tag::TEMPLATE_CHUNK => Ok(row.literal.clone()),
            tag::FUNCTION => Ok(Value::Function(code.clone(), i, self.scope)),
            tag::ARRAY => {
                let items = code.list(a);
                if items.len() > MAX_LIST {
                    return Err(Unsupported);
                }
                let mut values = Vec::with_capacity(items.len());
                for &item in items {
                    values.push(self.eval(code, item)?);
                }
                self.array(values)
            }
            tag::OBJECT => self.object(code, a),
            tag::IDENT | tag::MEMBER | tag::INDEX | tag::OPT_MEMBER | tag::OPT_INDEX => {
                let reference = self.reference(code, i)?;
                self.read(&reference)
            }
            tag::VAR | tag::LET | tag::CONST => {
                for &decl in code.list(a) {
                    let init = code.row(decl);
                    let name = code.row(init.a).name()?;
                    let value = self.eval(code, init.b)?;
                    self.bind(name, value, row.tag == tag::CONST)?;
                }
                Ok(Undefined)
            }
            tag::TEMPLATE => {
                let mut result = String::new();
                for &part in code.list(a) {
                    let value = self.eval(code, part)?.string();
                    if result.len() + value.len() > MAX_TEXT {
                        return Err(Unsupported);
                    }
                    result.push_str(&value);
                }
                Ok(Text(result.into()))
            }
            tag::IF | tag::CONDITIONAL => {
                let test = self.eval(code, a)?.truthy();
                self.eval(code, code.extra(b + u32::from(!test)))
            }
            tag::SEQUENCE => {
                let mut result = Undefined;
                for &part in code.list(a) {
                    result = self.eval(code, part)?;
                }
                Ok(result)
            }
            tag::RETURN => Err(Stop::Return(self.eval(code, a)?)),
            tag::BREAK => Err(Stop::Break),
            tag::CONTINUE => Err(Stop::Continue),
            tag::FOR_OF => {
                let Value::Array(index) = self.eval(code, code.extra(b))? else {
                    return Err(Unsupported);
                };
                let target = code.row(a);
                let outer = self.scope;
                for i in 0..MAX_LIST {
                    let Some(value) = self.arrays[index].get(i).cloned() else {
                        break;
                    };
                    self.charge(1)?;
                    let result = (|| {
                        if matches!(target.tag, tag::VAR | tag::LET | tag::CONST) {
                            let &[decl] = code.list(target.a) else {
                                return Err(Unsupported);
                            };
                            let name = code.row(code.row(decl).a).name()?;
                            if target.tag != tag::VAR {
                                if self.scopes.len() >= 512 {
                                    return Err(Unsupported);
                                }
                                self.scope = self.scopes.len();
                                self.scopes.push(Scope {
                                    parent: Some(outer),
                                    vars: Vec::new(),
                                });
                            }
                            self.bind(name, value, target.tag == tag::CONST)?;
                        } else {
                            let reference = self.reference(code, a)?;
                            self.assign(reference, value)?;
                        }
                        self.eval(code, code.extra(b + 1))
                    })();
                    self.scope = outer;
                    match result {
                        Err(Stop::Break) => break,
                        Err(Stop::Continue) | Ok(_) => (),
                        Err(other) => return Err(other),
                    }
                }
                Ok(Undefined)
            }
            tag::WHILE | tag::FOR | tag::DO_WHILE => {
                let (test, update, body) = match row.tag {
                    tag::FOR => {
                        self.eval(code, a)?;
                        (code.extra(b), code.extra(b + 1), code.extra(b + 2))
                    }
                    tag::WHILE => (a, 0, b),
                    _ => (b, 0, a),
                };
                let mut first = true;
                loop {
                    self.charge(1)?;
                    if test != 0
                        && !(first && row.tag == tag::DO_WHILE)
                        && !self.eval(code, test)?.truthy()
                    {
                        break;
                    }
                    first = false;
                    match self.eval(code, body) {
                        Err(Stop::Break) => break,
                        Err(Stop::Continue) | Ok(_) => (),
                        Err(other) => return Err(other),
                    }
                    if update != 0 {
                        self.eval(code, update)?;
                    }
                }
                Ok(Undefined)
            }
            tag::UNARY => {
                let v = self.eval(code, a)?;
                match b as u8 {
                    k if k == T::Not as u8 => Ok(Bool(!v.truthy())),
                    k if k == T::Plus as u8 => Ok(Number(v.number())),
                    k if k == T::Minus as u8 => Ok(Number(-v.number())),
                    k if k == T::KVoid as u8 => Ok(Undefined),
                    k if k == T::KTypeof as u8 => Ok(Value::text(match v {
                        Undefined => "undefined",
                        Number(_) => "number",
                        Bool(_) => "boolean",
                        Text(_) => "string",
                        Value::Function(..) => "function",
                        _ => "object",
                    })),
                    _ => Err(Unsupported),
                }
            }
            tag::PREFIX_UPDATE | tag::POSTFIX_UPDATE => {
                let r = self.reference(code, a)?;
                let old = self.read(&r)?.number();
                let new = Number(if b as u8 == T::Inc as u8 {
                    old + 1.0
                } else {
                    old - 1.0
                });
                let result = self.assign(r, new)?;
                Ok(if row.tag == tag::POSTFIX_UPDATE {
                    Number(old)
                } else {
                    result
                })
            }
            tag::CALL | tag::OPT_CALL => {
                let callee = code.row(a);
                let (receiver, key, direct) = match callee.tag {
                    tag::MEMBER | tag::INDEX | tag::OPT_MEMBER | tag::OPT_INDEX => {
                        let Ref::Property(base, name) = self.reference(code, a)? else {
                            return Err(Unsupported);
                        };
                        (base, name, None)
                    }
                    tag::IDENT => (Value::Window, callee.name()?, None),
                    _ => (Value::Window, Rc::from(""), Some(self.eval(code, a)?)),
                };
                let mut args = Vec::new();
                if code.list(b).len() > 32 {
                    return Err(Unsupported);
                }
                for &arg in code.list(b) {
                    args.push(self.eval(code, arg)?);
                }
                if let Some(func) = direct {
                    self.call_function(func, receiver, &args)
                } else {
                    self.call(receiver, &key, &args)
                }
            }
            k if (tag::ASSIGN_BASE..tag::BINARY_BASE).contains(&k) => {
                let target = self.reference(code, a)?;
                let op = T::Assign as u8 + (k - tag::ASSIGN_BASE);
                let value = if op == T::Assign as u8 {
                    self.eval(code, b)?
                } else {
                    let left = self.read(&target)?;
                    let token = if op == T::LogAndAssign as u8 {
                        T::LogAnd
                    } else if op == T::LogOrAssign as u8 {
                        T::LogOr
                    } else if op == T::NullishAssign as u8 {
                        T::Nullish
                    } else if op == T::AddAssign as u8 {
                        T::Plus
                    } else if op == T::SubAssign as u8 {
                        T::Minus
                    } else if op == T::MulAssign as u8 {
                        T::Star
                    } else if op == T::DivAssign as u8 {
                        T::Slash
                    } else if op == T::ModAssign as u8 {
                        T::Percent
                    } else {
                        return Err(Unsupported);
                    };
                    if short_circuits(&left, token as u8) {
                        return Ok(left);
                    }
                    binary(left, self.eval(code, b)?, token as u8)?
                };
                self.assign(target, value)
            }
            k if (tag::BINARY_BASE..tag::BINARY_BASE + 25).contains(&k) => {
                let left = self.eval(code, a)?;
                let op = T::Nullish as u8 + (k - tag::BINARY_BASE);
                if short_circuits(&left, op) {
                    return Ok(left);
                }
                binary(left, self.eval(code, b)?, op)
            }
            _ => Err(Unsupported),
        }
    }
}

fn short_circuits(left: &Value, op: u8) -> bool {
    (op == T::LogAnd as u8 && !left.truthy())
        || (op == T::LogOr as u8 && left.truthy())
        || (op == T::Nullish as u8 && !matches!(left, Null | Undefined))
}

fn binary(left: Value, right: Value, op: u8) -> Eval {
    let is = |t: T| op == t as u8;
    if is(T::LogAnd) || is(T::LogOr) || is(T::Nullish) {
        return Ok(right);
    }
    if is(T::Plus) && (matches!(left, Text(_)) || matches!(right, Text(_))) {
        let mut s = left.string();
        s.push_str(&right.string());
        if s.len() > MAX_TEXT {
            return Err(Unsupported);
        }
        return Ok(Text(s.into()));
    }
    if is(T::EqEq) || is(T::NotEq) || is(T::EqEqEq) || is(T::NotEqEq) {
        let equal = left.equal(&right, is(T::EqEqEq) || is(T::NotEqEq));
        return Ok(Bool(equal != (is(T::NotEq) || is(T::NotEqEq))));
    }
    let (a, b) = (left.number(), right.number());
    if is(T::Plus) {
        Ok(Number(a + b))
    } else if is(T::Minus) {
        Ok(Number(a - b))
    } else if is(T::Star) {
        Ok(Number(a * b))
    } else if is(T::Slash) {
        Ok(Number(a / b))
    } else if is(T::Percent) {
        // The freestanding guest has no fmod. Restrict remainder to exactly
        // representable integers instead of quietly rounding large operands.
        if a.abs() > 9_007_199_254_740_991.0
            || b.abs() > 9_007_199_254_740_991.0
            || (a as i64) as f64 != a
            || (b as i64) as f64 != b
        {
            return Err(Unsupported);
        }
        Ok(Number(if b == 0.0 {
            f64::NAN
        } else {
            ((a as i64) % (b as i64)) as f64
        }))
    } else if is(T::Lt) || is(T::Gt) || is(T::Le) || is(T::Ge) {
        let cmp = match (&left, &right) {
            (Text(x), Text(y)) => Some(x.encode_utf16().cmp(y.encode_utf16())),
            _ => a.partial_cmp(&b),
        };
        Ok(Bool(cmp.is_some_and(|c| {
            if is(T::Lt) {
                c.is_lt()
            } else if is(T::Gt) {
                c.is_gt()
            } else if is(T::Le) {
                c.is_le()
            } else {
                c.is_ge()
            }
        })))
    } else {
        Err(Unsupported)
    }
}

fn node_id(id: TreeNode) -> u32 {
    id.address().addr().get() as u32
}

impl Engine<'_> {
    fn find(&mut self, root: TreeNode, query: &str, by_id: bool) -> Eval<Option<TreeNode>> {
        Ok(self.select(root, query, by_id, false)?.pop())
    }

    fn select(
        &mut self,
        root: TreeNode,
        query: &str,
        by_id: bool,
        all: bool,
    ) -> Eval<Vec<TreeNode>> {
        let mut selected = Vec::new();
        if query.is_empty() || query.len() > 128 {
            return Ok(selected);
        }
        let mut stack: Vec<_> = self.doc[root].children.iter().rev().copied().collect();
        while let Some(id) = stack.pop() {
            self.charge(1)?;
            let n = &self.doc[id];
            if matches!(n.kind, Kind::Element)
                && if by_id {
                    n.element.id.as_ref() == query
                } else {
                    n.element.matches(query)
                }
            {
                selected.push(id);
                if !all || selected.len() >= MAX_LIST {
                    break;
                }
            }
            stack.extend(n.children.iter().rev());
        }
        Ok(selected)
    }

    fn content(&mut self, id: TreeNode, limit: usize) -> Eval<String> {
        let mut result = String::new();
        let mut stack = vec![id];
        while let Some(child) = stack.pop() {
            self.charge(1)?;
            let node = &self.doc[child];
            if result.len() + node.text.len() > limit {
                return Err(Unsupported);
            }
            result.push_str(&node.text);
            stack.extend(node.children.iter().rev());
        }
        Ok(result)
    }

    fn make_node(&mut self, name: &str) -> Eval<TreeNode> {
        self.write(name.len())?;
        let mut n = Node::new(Kind::Element);
        let lower = name.to_ascii_lowercase();
        n.flow = match lower.as_str() {
            "p" | "div" | "main" | "ul" | "ol" | "section" | "article" | "pre" | "title" | "br" => {
                Flow::Block
            }
            "h1" | "h2" | "h3" | "h4" | "h5" | "h6" => {
                n.heading = true;
                Flow::Block
            }
            "b" | "i" | "em" | "strong" | "span" | "small" | "a" | "button" | "code" => {
                Flow::Inline
            }
            "li" => Flow::Item,
            _ => return Err(Unsupported),
        };
        n.element.tag = TagId::for_name(&lower);
        Ok(self.doc.create(n))
    }

    fn make_text(&mut self, value: String) -> Eval<TreeNode> {
        self.write(value.len())?;
        let mut n = Node::new(Kind::Text);
        n.text = value;
        Ok(self.doc.create(n))
    }

    fn replace_text(&mut self, id: TreeNode, value: String) -> Eval<()> {
        self.write(value.len())?;
        if matches!(self.doc[id].kind, Kind::Text) {
            self.doc[id].text = value;
            return Ok(());
        }
        self.doc[id].text.clear();
        for child in core::mem::take(&mut self.doc[id].children) {
            self.doc[child].parent = None;
        }
        if !value.is_empty() {
            let mut n = Node::new(Kind::Text);
            n.text = value;
            let text_id = self.doc.create(n);
            self.doc.insert(id, text_id, 0);
        }
        Ok(())
    }

    // Parse small HTML fragments with the same LibWeb tokenizer and tree
    // builder as the main document. Copy only presentation fields: handles
    // (including form owners) are document-local, and resource discovery
    // and script collection have already finished.
    fn fragment(&mut self, id: TreeNode, html: &str, replace: bool) -> Eval<()> {
        if html.len() > 4096 || !matches!(self.doc[id].kind, Kind::Element) {
            return Err(Unsupported);
        }
        self.write(html.len())?;
        self.charge(html.len() / 8 + 4)?;
        let mut fragment = Document::parse(&format!("<body>{html}"));
        let count = fragment.nodes.len();
        if count > 256 {
            return Err(Unsupported);
        }
        self.writes = self.writes.checked_sub(count).ok_or(Unsupported)?;
        let body = fragment
            .nodes
            .iter()
            .position(|n| n.element.tag == TagId::for_name("body"))
            .map(handle)
            .ok_or(Unsupported)?;
        let mut pending: Vec<_> = fragment[body]
            .children
            .iter()
            .rev()
            .map(|&child| (id, child))
            .collect();
        if replace {
            self.replace_text(id, String::new())?;
        }
        while let Some((parent, old)) = pending.pop() {
            let src = core::mem::replace(&mut fragment[old], Node::new(Kind::Other));
            if !matches!(src.kind, Kind::Text | Kind::Element)
                || [
                    "script", "style", "template", "base", "title", "link", "iframe",
                ]
                .iter()
                .any(|name| src.element.tag == TagId::for_name(name))
            {
                continue;
            }
            let mut fresh = Node::new(src.kind);
            fresh.element = src.element;
            fresh.style = src.style;
            fresh.text = src.text;
            fresh.href = src.href;
            fresh.heading = src.heading;
            fresh.flow = src.flow;
            let child = self.doc.create(fresh);
            self.doc.insert(parent, child, usize::MAX);
            pending.extend(src.children.into_iter().rev().map(|old| (child, old)));
        }
        Ok(())
    }

    fn get(&mut self, receiver: &Value, key: &str) -> Eval {
        let node = |id: Option<TreeNode>| id.map(Value::Node).unwrap_or(Null);
        match receiver {
            Value::Object(i) => Ok(self.objects[*i]
                .iter()
                .find(|(k, _)| k.as_ref() == key)
                .map(|(_, v)| v.clone())
                .unwrap_or(Undefined)),
            Value::Array(i) if key == "length" => Ok(Number(self.arrays[*i].len() as f64)),
            Value::Array(i) => Ok(key
                .parse::<usize>()
                .ok()
                .and_then(|n| self.arrays[*i].get(n))
                .cloned()
                .unwrap_or(Undefined)),
            Value::Document => match key {
                "body" | "head" => Ok(node(self.find(handle(0), key, false)?)),
                "documentElement" => Ok(node(self.find(handle(0), "html", false)?)),
                "title" => match self.find(handle(0), "title", false)? {
                    Some(id) => Ok(Text(self.content(id, MAX_TEXT)?.into())),
                    None => Ok(Value::text("")),
                },
                _ => Ok(Undefined),
            },
            Value::Window => Ok(self.lookup(key)),
            Value::Event(id) if matches!(key, "target" | "currentTarget") => Ok(Value::Node(*id)),
            Value::Node(id) => {
                let n = &self.doc[*id];
                match key {
                    "textContent" | "innerText" => Ok(Text(self.content(*id, MAX_TEXT)?.into())),
                    "classList" => Ok(Value::Classes(*id)),
                    "className" => Ok(Value::text(&n.element.classes)),
                    "style" => Ok(Value::Style(*id)),
                    "id" => Ok(Value::text(&n.element.id)),
                    "href" => Ok(Value::text(&n.href)),
                    "hidden" => Ok(Bool(
                        n.flow == Flow::Hidden || n.style.display == Some(Display::Hidden),
                    )),
                    "value" => Ok(n
                        .form
                        .as_ref()
                        .map(|field| Value::text(&field.value))
                        .unwrap_or(Undefined)),
                    "checked" => Ok(n
                        .form
                        .as_ref()
                        .map(|field| Bool(field.checked))
                        .unwrap_or(Undefined)),
                    "parentElement" | "parentNode" => Ok(node(n.parent)),
                    "firstChild" => Ok(node(n.children.first().copied())),
                    "lastChild" => Ok(node(n.children.last().copied())),
                    _ => Ok(Undefined),
                }
            }
            Value::Style(id) if key == "display" => {
                Ok(Value::text(match self.doc[*id].style.display {
                    Some(Display::Hidden) => "none",
                    Some(Display::Block) => "block",
                    Some(Display::Inline) => "inline",
                    _ => "",
                }))
            }
            Text(s) if key == "length" => Ok(Number(s.encode_utf16().count() as f64)),
            Text(s) => Ok(s
                .chars()
                .nth(key.parse().map_err(|_| Unsupported)?)
                .map(|c| Text(c.to_string().into()))
                .unwrap_or(Undefined)),
            _ => Ok(Undefined),
        }
    }

    fn set(&mut self, receiver: Value, key: &str, value: &Value) -> Eval<()> {
        if let Value::Object(i) = receiver {
            if let Some((_, entry)) = self.objects[i].iter_mut().find(|(k, _)| k.as_ref() == key) {
                *entry = value.clone();
            } else {
                if key.len() > 128 || self.objects[i].len() >= 128 {
                    return Err(Unsupported);
                }
                self.reserve_cells(1)?;
                self.objects[i].push((Rc::from(key), value.clone()));
            }
            return Ok(());
        }
        if let Value::Array(i) = receiver {
            let index = key.parse::<usize>().map_err(|_| Unsupported)?;
            if index >= MAX_LIST {
                return Err(Unsupported);
            }
            if index >= self.arrays[i].len() {
                self.reserve_cells(index + 1 - self.arrays[i].len())?;
                self.arrays[i].resize(index + 1, Undefined);
            }
            self.arrays[i][index] = value.clone();
            return Ok(());
        }
        if key == "onclick" || key == "onload" {
            let target = match receiver {
                Value::Node(id) => id,
                Value::Window | Value::Document => handle(0),
                _ => return Err(Unsupported),
            };
            return self.listen(target, &key[2..], value.clone(), true);
        }
        if matches!(receiver, Value::Document) && key == "title" {
            let id = if let Some(id) = self.find(handle(0), "title", false)? {
                id
            } else {
                let head = self.find(handle(0), "head", false)?.ok_or(Unsupported)?;
                let id = self.make_node("title")?;
                self.doc.insert(head, id, usize::MAX);
                id
            };
            return self.replace_text(id, value.string());
        }
        if let Value::Style(id) = receiver {
            let mut name = String::new();
            if key.len() > 64 || !key.bytes().all(|c| c.is_ascii_alphabetic() || c == b'-') {
                return Err(Unsupported);
            }
            for c in key.chars() {
                if c.is_ascii_uppercase() {
                    name.push('-');
                }
                name.push(c.to_ascii_lowercase());
            }
            let css = format!("{}:{}", name, value.string());
            self.write(css.len())?;
            self.doc[id].style.merge(Style::from_str(&css));
            return Ok(());
        }
        let Value::Node(id) = receiver else {
            return Err(Unsupported);
        };
        if key == "innerHTML" {
            let html = if matches!(value, Null) {
                String::new()
            } else {
                value.string()
            };
            return self.fragment(id, &html, true);
        }
        if key == "textContent" || key == "innerText" {
            return self.replace_text(
                id,
                if matches!(value, Null) {
                    String::new()
                } else {
                    value.string()
                },
            );
        }
        let text = value.string();
        self.write(text.len())?;
        let n = &mut self.doc[id];
        match key {
            "className" | "class" => n.element.classes = text.into_boxed_str(),
            "id" => n.element.id = text.into_boxed_str(),
            "href"
                if n.element.tag == TagId::for_name("a")
                    && text.len() < 512
                    && !text.chars().any(char::is_control) =>
            {
                n.href = text
            }
            "hidden" => {
                if n.flow == Flow::Hidden
                    && !value.truthy()
                    && n.element.tag != TagId::for_name("script")
                    && n.element.tag != TagId::for_name("style")
                    && n.element.tag != TagId::for_name("template")
                {
                    n.flow = Flow::Inline;
                }
                n.style.display = if value.truthy() {
                    Some(Display::Hidden)
                } else {
                    None
                };
            }
            "style" => n.style = Style::from_str(&text),
            "value" => n.form.as_mut().ok_or(Unsupported)?.value = text,
            "checked" => n.form.as_mut().ok_or(Unsupported)?.checked = value.truthy(),
            _ => return Err(Unsupported),
        }
        Ok(())
    }

    fn classes(&mut self, id: TreeNode, key: &str, args: &[Value]) -> Eval {
        let name = args.first().ok_or(Unsupported)?.string();
        if name.is_empty() || name.bytes().any(|b| b.is_ascii_whitespace()) {
            return Err(Unsupported);
        }
        let classes = &self.doc[id].element.classes;
        let has = classes.split_ascii_whitespace().any(|c| c == name);
        let enable = match key {
            "contains" => return Ok(Bool(has)),
            "add" => true,
            "remove" => false,
            "toggle" => args.get(1).map(|a| a.truthy()).unwrap_or(!has),
            _ => return Err(Unsupported),
        };
        if has != enable {
            let mut parts: Vec<_> = classes
                .split_ascii_whitespace()
                .filter(|&s| s != name)
                .collect();
            if enable {
                parts.push(&name);
            }
            let updated = parts.join(" ");
            self.write(updated.len())?;
            self.doc[id].element.classes = updated.into_boxed_str();
        }
        Ok(if key == "toggle" {
            Bool(enable)
        } else {
            Undefined
        })
    }

    fn call(&mut self, receiver: Value, key: &str, args: &[Value]) -> Eval {
        let arg = args.first().unwrap_or(&Undefined);
        if let Value::Array(i) = receiver {
            return self.array_method(i, key, args);
        }
        if let Value::Object(_) = receiver {
            let function = self.get(&receiver, key)?;
            return self.call_function(function, receiver, args);
        }
        if key == "addEventListener" {
            let target = match receiver {
                Value::Node(id) => id,
                Value::Document | Value::Window => handle(0),
                _ => return Err(Unsupported),
            };
            self.listen(
                target,
                &arg.string(),
                args.get(1).ok_or(Unsupported)?.clone(),
                false,
            )?;
            return Ok(Undefined);
        }
        if matches!(key, "querySelector" | "querySelectorAll" | "getElementById") {
            let root = match receiver {
                Value::Node(id) if key != "getElementById" => id,
                Value::Document => handle(0),
                _ => return Err(Unsupported),
            };
            if key == "querySelectorAll" {
                let ids = self.select(root, &arg.string(), false, true)?;
                return self.array(ids.into_iter().map(Value::Node).collect());
            }
            return Ok(self
                .find(root, &arg.string(), key == "getElementById")?
                .map(Value::Node)
                .unwrap_or(Null));
        }
        match receiver {
            // This worker executes scripts after parsing. A write appends a
            // fragment to the body, without reopening the document stream.
            Value::Document if key == "write" || key == "writeln" => {
                let body = self.find(handle(0), "body", false)?.ok_or(Unsupported)?;
                let mut html = String::new();
                for item in args {
                    html.push_str(&item.string());
                    if html.len() > 4096 {
                        return Err(Unsupported);
                    }
                }
                if key == "writeln" {
                    html.push('\n');
                }
                self.fragment(body, &html, false)?;
                Ok(Undefined)
            }
            Value::Document if key == "createElement" => {
                Ok(Value::Node(self.make_node(&arg.string())?))
            }
            Value::Document if key == "createTextNode" => {
                Ok(Value::Node(self.make_text(arg.string())?))
            }
            Value::Node(id) => match key {
                "setAttribute" => {
                    self.set(receiver, &arg.string(), args.get(1).ok_or(Unsupported)?)?;
                    Ok(Undefined)
                }
                "getAttribute" => {
                    let k = arg.string();
                    self.get(&receiver, if k == "class" { "className" } else { &k })
                }
                "remove" => {
                    self.write(0)?;
                    self.doc.remove(id);
                    Ok(Undefined)
                }
                "append" | "appendChild" => {
                    for item in args {
                        self.write(0)?;
                        let child = match item {
                            Value::Node(child) => *child,
                            _ if key == "append" => self.make_text(item.string())?,
                            _ => return Err(Unsupported),
                        };
                        if self.doc.cannot_insert(id, child)
                            || !matches!(self.doc[id].kind, Kind::Element)
                        {
                            return Err(Unsupported);
                        }
                        self.doc.insert(id, child, usize::MAX);
                    }
                    Ok(if key == "appendChild" {
                        arg.clone()
                    } else {
                        Undefined
                    })
                }
                _ => Err(Unsupported),
            },
            Value::Window => {
                let fun = self.lookup(key);
                if matches!(fun, Value::Function(..)) {
                    return self.call_function(fun, Value::Window, args);
                }
                match key {
                    "String" => Ok(Text(arg.string().into())),
                    "Number" => Ok(Number(arg.number())),
                    "Boolean" => Ok(Bool(arg.truthy())),
                    _ => Err(Unsupported),
                }
            }
            Value::Console if matches!(key, "log" | "warn" | "error" | "info") => Ok(Undefined),
            Value::Event(_) if key == "preventDefault" => Ok(Undefined),
            Value::Classes(id) => self.classes(id, key, args),
            Text(s) => {
                let text = match key {
                    "toUpperCase" => s.to_uppercase(),
                    "toLowerCase" => s.to_lowercase(),
                    "trim" => s.trim().into(),
                    "includes" => return Ok(Bool(s.contains(&arg.string()))),
                    "toString" => s.to_string(),
                    _ => return Err(Unsupported),
                };
                if text.len() > MAX_TEXT {
                    return Err(Unsupported);
                }
                Ok(Text(text.into()))
            }
            _ if key == "toString" => Ok(Text(receiver.string().into())),
            _ => Err(Unsupported),
        }
    }

    fn array_method(&mut self, id: usize, key: &str, args: &[Value]) -> Eval {
        let len = self.arrays[id].len();
        match key {
            "push" => {
                if len + args.len() > MAX_LIST {
                    return Err(Unsupported);
                }
                self.reserve_cells(args.len())?;
                self.arrays[id].extend_from_slice(args);
                Ok(Number(self.arrays[id].len() as f64))
            }
            "join" | "toString" => {
                let separator = args
                    .first()
                    .map(Value::string)
                    .unwrap_or_else(|| ",".into());
                self.charge(len)?;
                let mut text = String::new();
                for (n, item) in self.arrays[id].iter().enumerate() {
                    if n != 0 {
                        text.push_str(&separator);
                    }
                    if !matches!(item, Null | Undefined) {
                        text.push_str(&item.string());
                    }
                    if text.len() > MAX_TEXT {
                        return Err(Unsupported);
                    }
                }
                Ok(Text(text.into()))
            }
            "forEach" | "map" | "filter" => {
                let callback = args.first().ok_or(Unsupported)?;
                let this = args.get(1).unwrap_or(&Undefined);
                let mut output = Vec::new();
                for i in 0..len {
                    let value = self.arrays[id][i].clone();
                    let result = self.call_function(
                        callback.clone(),
                        this.clone(),
                        &[value.clone(), Number(i as f64), Value::Array(id)],
                    )?;
                    if key == "map" {
                        output.push(result);
                    } else if key == "filter" && result.truthy() {
                        output.push(value);
                    }
                }
                if key == "forEach" {
                    Ok(Undefined)
                } else {
                    self.array(output)
                }
            }
            _ => Err(Unsupported),
        }
    }

    fn listen(
        &mut self,
        target: TreeNode,
        event: &str,
        function: Value,
        property: bool,
    ) -> Eval<()> {
        if !matches!(event, "click" | "load" | "DOMContentLoaded") {
            return Ok(());
        }
        if property {
            self.listeners
                .retain(|l| l.target != target || l.event.as_ref() != event || !l.property);
        }
        if matches!(function, Value::Function(..)) {
            if self.listeners.len() >= 128 {
                return Err(Unsupported);
            }
            self.listeners.push(Listener {
                target,
                event: Rc::from(event),
                function,
                property,
            });
        }
        if event == "click" {
            let attached = self
                .listeners
                .iter()
                .any(|l| l.target == target && l.event.as_ref() == "click");
            self.doc[target].action = if attached { node_id(target) } else { 0 };
        }
        Ok(())
    }

    fn dispatch(&mut self, target: TreeNode, event: &str) {
        let listeners: Vec<_> = self
            .listeners
            .iter()
            .filter(|l| l.target == target && l.event.as_ref() == event)
            .map(|l| l.function.clone())
            .collect();
        let this = if target == handle(0) {
            Value::Window
        } else {
            Value::Node(target)
        };
        for listener in listeners {
            if self.steps == 0 {
                break;
            }
            let _ = self.call_function(listener, this.clone(), &[Value::Event(target)]);
        }
    }

    fn compile(&mut self, source: &str) -> Eval<Rc<Code>> {
        if self.steps == 0 || source.is_empty() {
            return Err(Unsupported);
        }
        self.source_bytes = self
            .source_bytes
            .checked_sub(source.len())
            .ok_or(Unsupported)?;
        self.source_count = self.source_count.checked_sub(1).ok_or(Unsupported)?;
        Code::parse(source).ok_or(Unsupported)
    }

    // Parse an attribute as a function body. Never evaluate the wrapped
    // program: a stray closing brace could otherwise run code before a click.
    fn click_handler(&mut self, source: &str) -> Eval {
        if source.len() > self.source_bytes {
            return Err(Unsupported);
        }
        let code = self.compile(&format!("(function(event){{\n{source}\n}})"))?;
        let root = code.row(code.root);
        if root.tag != tag::PROGRAM {
            return Err(Unsupported);
        }
        let &[statement] = code.list(root.a) else {
            return Err(Unsupported);
        };
        let mut function = statement;
        for kind in [tag::EXPR_STMT, tag::PAREN] {
            let row = code.row(function);
            if row.tag != kind {
                return Err(Unsupported);
            }
            function = row.a;
        }
        if code.row(function).tag != tag::FUNCTION {
            return Err(Unsupported);
        }
        Ok(Value::Function(code, function, 0))
    }

    fn execute(&mut self, source: &str) -> Eval {
        let code = self.compile(source)?;
        self.eval(&code, code.root)
    }
}

pub(super) fn run(document: &mut Document, clicks: &[u32]) {
    let mut vm = Engine {
        doc: document,
        scopes: vec![Scope {
            parent: None,
            vars: Vec::new(),
        }],
        scope: 0,
        objects: Vec::new(),
        arrays: Vec::new(),
        cells: 2048,
        this: Value::Window,
        listeners: Vec::new(),
        steps: MAX_STEPS,
        depth: 0,
        writes: MAX_WRITES,
        source_bytes: MAX_SOURCE,
        source_count: 48,
        text_bytes: 128 * 1024,
    };
    // Visit only connected nodes. Template contents stay detached. A script
    // cannot schedule more source by appending a node while the list runs.
    let mut pending = vec![handle(0)];
    let mut scripts = Vec::new();
    let mut handlers = Vec::new();
    while let Some(id) = pending.pop() {
        let node = &vm.doc[id];
        if node.element.tag == TagId::for_name("script") && scripts.len() < 48 {
            let ty = node.script_type.trim();
            if ty.is_empty()
                || [
                    "text/javascript",
                    "application/javascript",
                    "application/ecmascript",
                    "text/ecmascript",
                ]
                .iter()
                .any(|v| ty.eq_ignore_ascii_case(v))
            {
                scripts.push(id);
            }
        }
        pending.extend(node.children.iter().rev());
        let handler = core::mem::take(&mut vm.doc[id].onclick);
        if !handler.trim().is_empty() && handlers.len() < 48 {
            handlers.push((id, handler));
        }
    }
    for (id, source) in handlers {
        if let Ok(handler) = vm.click_handler(&source) {
            let _ = vm.listen(id, "click", handler, true);
        }
    }
    for id in scripts {
        let source = if vm.doc[id].script_src.is_empty() {
            let Ok(text) = vm.content(id, MAX_SOURCE) else {
                continue;
            };
            text
        } else {
            core::mem::take(&mut vm.doc[id].external)
        };
        let _ = vm.execute(&source);
    }
    vm.dispatch(handle(0), "DOMContentLoaded");
    vm.dispatch(handle(0), "load");
    for &click in clicks.iter().take(64) {
        if click == 0 || click as usize > vm.doc.nodes.len() {
            continue;
        }
        let target = handle(click as usize - 1);
        if vm.doc[target].action == click {
            vm.dispatch(target, "click");
        }
    }
}
