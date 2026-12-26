// Host checks link the exact LibJS parser library built for the guest worker.
use vibe_js::{columns::tag, parse, token::T};

fn main() {
    fixtures(std::path::Path::new(&std::env::args().nth(1).unwrap()));
    parse(
        r#"const twice = x => x * 2; let pi = twice(1.57);"#,
        |program| {
            let t = program.tree;
            assert_eq!(t.tag(t.root), tag::PROGRAM);
            let statements = t.list(t.a(t.root));
            assert_eq!(statements.len(), 2);
            let first = statements[0];
            assert_eq!(t.tag(first), tag::CONST);
            let decl = t.list(t.a(first))[0];
            assert_eq!(program.name(t.a(t.a(decl))), "twice");
            let function = t.b(decl);
            assert_eq!(t.tag(function), tag::FUNCTION);
            let extra = t.a(function);
            let params = t.list(t.extra(extra));
            assert_eq!(program.name(t.a(params[0])), "x");
            let body = t.extra(extra + 1);
            assert_eq!(
                t.tag(body),
                tag::BINARY_BASE + (T::Star as u8 - T::Nullish as u8)
            );
            assert_eq!(program.number(t.b(body)), 2.0);
            assert_eq!(t.extra(extra + 3), 1);
            let call = t.b(t.list(t.a(statements[1]))[0]);
            assert_eq!(t.tag(call), tag::CALL);
            assert_eq!(program.number(t.list(t.b(call))[0]), 1.57);
        },
    )
    .expect("arrow body and declarations");
    parse(
        r#"let 名 = "\u{1f600}\n\t"; let result = `\x41${名}\u0042`;"#,
        |p| {
            let t = p.tree;
            let values = (1..=t.root)
                .filter_map(|i| match t.tag(i) {
                    tag::STR | tag::TEMPLATE_CHUNK => Some(p.string(i)),
                    tag::IDENT => Some(p.name(t.a(i))),
                    _ => None,
                })
                .collect::<Vec<_>>();
            assert_eq!(values, ["名", "😀\n\t", "result", "A", "名", "B"]);
        },
    )
    .expect("escaped strings, template chunks and Unicode identifiers");
    parse("0x1f; 0B100; 0o70; 1_000; 0050; .5; 1e3; 23n;", |p| {
        let t = p.tree;
        let values = (1..=t.root)
            .filter(|&i| matches!(t.tag(i), tag::NUM | tag::BIGINT))
            .map(|i| p.number(i))
            .collect::<Vec<_>>();
        assert_eq!(values, [31., 4., 56., 1000., 40., 0.5, 1000., 23.]);
    })
    .expect("numeric literal forms");
    let large = format!(
        "0x400000000000021; 0x10000000000000800; 0x10000000000000801; 0x1{};",
        "0".repeat(256)
    );
    parse(&large, |p| {
        let t = p.tree;
        let values = t
            .list(t.a(t.root))
            .iter()
            .map(|&s| p.number(t.a(s)))
            .collect::<Vec<_>>();
        assert_eq!(
            values,
            [
                288230376151711808.,
                18446744073709551616.,
                18446744073709555712.,
                f64::INFINITY
            ]
        );
    })
    .expect("round large integer literals once");
    for source in [
        "return 42;",
        "let x = ;",
        "let x; let x;",
        "const 🚀=2;",
        "'use strict'; 007;",
        "`abc",
    ] {
        assert!(
            parse(source, |_| ()).is_none(),
            "invalid source accepted: {source}"
        );
    }
    assert!(parse(&"(".repeat(20000), |_| ()).is_none());
    assert!(parse(&" ".repeat(32769), |_| ()).is_none());
    assert!(parse(&";".repeat(32768), |_| ()).is_some());
    println!("PASS LibJS parser, functions, names, literals, syntax errors and input bounds");
}

// Upstream AST dumps keep their top-level statements in a regular tree
// format. Check their number, order and kinds. This covers syntax only.
fn fixtures(root: &std::path::Path) {
    use std::fs;
    let mut count = 0;
    let mut statements = 0;
    let mut excluded = 0;
    for file in fs::read_dir(root.join("input")).unwrap() {
        let path = file.unwrap().path();
        let source = fs::read_to_string(&path).unwrap();
        let expected = fs::read_to_string(
            root.join("expected")
                .join(path.file_name().unwrap())
                .with_extension("txt"),
        )
        .unwrap();
        if expected.starts_with("Program (module)") || expected.contains("RegExpLiteral") {
            // Neither module evaluation nor regular expressions are available.
            assert!(
                parse(&source, |_| ()).is_none(),
                "unexpectedly accepted {path:?}"
            );
            excluded += 1;
            continue;
        }
        assert!(expected.starts_with("Program (script)"));
        let kinds = expected
            .lines()
            .filter_map(|line| {
                let contents = line
                    .strip_prefix("├─ ")
                    .or_else(|| line.strip_prefix("└─ "))?;
                let kind = contents
                    .split_whitespace()
                    .next()
                    .unwrap()
                    .trim_end_matches('*');
                Some(kind)
            })
            .collect::<Vec<_>>();
        let actual = parse(&source, |p| {
            let tree = p.tree;
            tree.list(tree.a(tree.root))
                .iter()
                .map(|&node| {
                    let mut node = node;
                    while tree.tag(node) == tag::SCOPED {
                        node = tree.a(node);
                    }
                    match tree.tag(node) {
                        tag::BLOCK => "BlockStatement",
                        tag::CLASS_DECL => "ClassDeclaration",
                        tag::DO_WHILE => "DoWhileStatement",
                        tag::EXPR_STMT => "ExpressionStatement",
                        tag::FOR_IN => "ForInStatement",
                        tag::FOR_OF => "ForOfStatement",
                        tag::FOR => "ForStatement",
                        tag::FUNCTION_DECL => {
                            assert!(tree.a(tree.a(node)) != 0, "unretained function {path:?}");
                            assert!(!p.name(tree.b(node)).is_empty());
                            "FunctionDeclaration"
                        }
                        tag::IF => "IfStatement",
                        tag::LABELED => "LabelledStatement",
                        tag::VAR | tag::LET | tag::CONST => "VariableDeclaration",
                        tag => panic!("unexpected statement tag {tag} in {path:?}"),
                    }
                })
                .collect::<Vec<_>>()
        })
        .unwrap_or_else(|| panic!("syntax error in {path:?}"));
        assert_eq!(actual, kinds, "{path:?}");
        statements += kinds.len();
        count += 1;
    }
    assert_eq!((count, excluded), (97, 4));
    println!(
        "PASS {statements} top-level statement kinds from {count} Ladybird AST fixtures and {excluded} unsupported script rejections"
    );
}
