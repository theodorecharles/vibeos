// Freestanding VibeOS bridge for the pinned LibJS parser.
extern crate alloc;
extern crate self as ak;
extern crate self as libunicode_rust;

mod character_types;
mod fast_hash;
mod region;
mod zone;
#[allow(dead_code)]
mod zone_map;
use alloc::{string::String, vec::Vec};
use columns::tag;
use core::slice::{
    from_raw_parts as slice_from_raw_parts, from_raw_parts_mut as slice_from_raw_parts_mut,
};
use escapes::{EscapeMode, decode_escape_sequences};
use intern::Interner;
use zone::{Zone, ZoneVec};
use zone_map::{ZoneMap, ZoneSet};

mod stack {
    pub fn limit_for_budget(bytes: usize) -> usize {
        let marker = 0u8;
        (&raw const marker as usize).saturating_sub(bytes)
    }
}

#[derive(Clone, Copy)]
pub struct Program<'t> {
    pub tree: tree::TreeView<'t>,
    pub source: &'t [u16],
    names: &'t Interner<'t>,
}

impl Program<'_> {
    pub fn name(&self, id: u32) -> String {
        if id as usize >= self.names.len() {
            return String::new();
        }
        String::from_utf8_lossy(self.names.text(id)).into_owned()
    }

    pub fn string(&self, node: u32) -> String {
        let tree = self.tree;
        let (from, end, mode) = if tree.tag(node) == tag::TEMPLATE_CHUNK {
            let start = tree.a(node);
            (
                start,
                start + (tree.b(node) >> 1),
                EscapeMode::TaggedTemplate,
            )
        } else if matches!(tree.tag(node), tag::STR | tag::STR_KEY) {
            (
                tree.pos(node) + 1,
                tree.a(node).saturating_sub(1),
                EscapeMode::StringLiteral,
            )
        } else {
            return String::new();
        };
        let Some(units) = self.source.get(from as usize..end as usize) else {
            return String::new();
        };
        let mut decoded = Vec::with_capacity(units.len());
        decode_escape_sequences(units, mode, |u| decoded.push(u));
        String::from_utf16_lossy(&decoded)
    }

    pub fn number(&self, node: u32) -> f64 {
        if !matches!(self.tree.tag(node), tag::NUM | tag::NUM_KEY | tag::BIGINT) {
            return f64::NAN;
        }
        let Some(units) = self
            .source
            .get(self.tree.pos(node) as usize..self.tree.a(node) as usize)
        else {
            return f64::NAN;
        };
        let text: String = units
            .iter()
            .map(|&c| c as u8 as char)
            .filter(|c| !matches!(c, '_' | 'n'))
            .collect();
        let (digits, radix) = match text.as_bytes() {
            [b'0', b'x' | b'X', ..] => (&text[2..], 16),
            [b'0', b'b' | b'B', ..] => (&text[2..], 2),
            [b'0', b'o' | b'O', ..] => (&text[2..], 8),
            [b'0', _, ..] if text.bytes().all(|c| (b'0'..=b'7').contains(&c)) => (&text[1..], 8),
            _ => return text.parse().unwrap_or(f64::NAN),
        };
        binary_integer(digits, radix)
    }
}

// The lexer checked the base and digits. Convert a binary, octal or hex
// integer to a Number with one rounding step even when it exceeds u64.
// Accumulating into a float per digit would discard the last significant
// bit in values such as 0x400000000000021.
fn binary_integer(digits: &str, radix: u32) -> f64 {
    if let Ok(value) = u64::from_str_radix(digits, radix) {
        return value as f64;
    }
    let mut bits = 0;
    let mut head = 0u64;
    let mut tail = false;
    for c in digits.chars() {
        let Some(digit) = c.to_digit(radix) else {
            return f64::NAN;
        };
        for shift in (0..radix.trailing_zeros()).rev() {
            let bit = (digit >> shift) & 1;
            if bits == 0 && bit == 0 {
                continue;
            }
            bits += 1;
            if bits > 1024 {
                return f64::INFINITY;
            }
            if bits <= 54 {
                head = (head << 1) | u64::from(bit);
            } else {
                tail |= bit != 0;
            }
        }
    }
    // head holds 53 significant bits and the guard bit. A carry into
    // bit 53 doubles the power of two when converting to f64.
    let round = head & 1 != 0 && (tail || head & 2 != 0);
    let significand = (head >> 1) + u64::from(round);
    (significand as f64) * f64::from_bits((bits - 53 + 1023) << 52)
}

/// Parse one classic script with LibJS's full tree (no lazy reparsing).
/// The evaluator borrows names, statements, source and function bodies only
/// while the job is alive. Syntax errors never reach the evaluator.
pub fn parse<R>(source: &str, evaluate: impl FnOnce(Program<'_>) -> R) -> Option<R> {
    if source.len() > 32 * 1024 {
        return None;
    }
    let units: Vec<u16> = source.encode_utf16().collect();
    let zone = Zone::new(8 << 20, c"LibJS");
    let names = Interner::initial(&zone);
    let mut parser = base::Parser::new(
        &zone,
        &units,
        false,
        base::Mode::Full,
        &names.tables(),
        |_, _, _| Err(base::RegexCheckError::Invalid("RegExp is unavailable")),
        Some(stack::limit_for_budget(384 * 1024)),
    );
    let root = parser.parse_program();
    if parser.err.is_some() {
        return None;
    }
    let tree = tree::TreeView {
        ast: parser.ast.into_columns(),
        root,
        first_token_start: parser.first_token_start,
        is_strict_mode: parser.strict,
        has_top_level_await: false,
        eval_referenced_private_names: &[],
        annexb_function_names: parser.annexb_function_names.take().into_slice(),
    };
    Some(evaluate(Program {
        tree,
        source: &units,
        names: &parser.interner,
    }))
}
