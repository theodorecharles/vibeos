//! CSS declarations and selector matching for the protected VibeOS HTML worker.
//! LibWeb tokenizes input, including comments, escapes and block boundaries.
use crate::Utf16View;
use crate::lexer::{Kind, Lexer, Token, flag, name_of, string_of};
use crate::prelude::*;
use crate::token::TagId;

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Display {
    Hidden,
    Inline,
    Block,
}

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Align {
    Left,
    Center,
    Right,
}

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Length {
    Auto,
    Px(i32),
    Percent(i32),
    Em(i32), // Hundredths of the current font size.
}

impl Length {
    pub fn resolve(self, reference: i32, font_px: i32) -> i32 {
        let scale = |value: i32, factor: i32| {
            let product = value as i64 * factor as i64;
            ((product + 50 * product.signum()) / 100).clamp(-32768, 32768) as i32
        };
        match self {
            Self::Auto => reference,
            Self::Px(px) => px,
            Self::Percent(n) => scale(reference, n),
            Self::Em(n) => scale(font_px, n),
        }
    }
}

#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub enum Case {
    #[default]
    Normal,
    Upper,
    Lower,
}

// The renderer uses 24-bit RGB. Keep transparent distinct from black.
pub const TRANSPARENT: u32 = 1 << 24;

// Merge each longhand independently, including the four sides of a shorthand.
// A later declaration in the same importance group always wins. Sheet rules
// are stably sorted by specificity before inline declarations are applied.
fn assign<T>(
    dest: &mut Option<T>,
    source: Option<T>,
    mask: &mut u64,
    priority: u64,
    bit: &mut u64,
) {
    if source.is_some() && (*mask & *bit == 0 || priority & *bit != 0) {
        *dest = source;
        *mask |= priority & *bit;
    }
    *bit <<= 1;
}

macro_rules! properties {
    ($($field:ident : $ty:ty),* $(,)?) => {
        #[derive(Clone, Copy, Debug, Default)]
        pub struct Style {
            $(pub $field: Option<$ty>,)*
            pub margin: [Option<Length>; 4], // top, right, bottom, left
            pub padding: [Option<Length>; 4],
            important: u64,
        }

        impl Style {
            pub fn merge(&mut self, other: Style) {
                let mut bit = 1u64;
                $(assign(&mut self.$field, other.$field, &mut self.important, other.important, &mut bit);)*
                for side in 0..4 {
                    assign(&mut self.margin[side], other.margin[side], &mut self.important, other.important, &mut bit);
                    assign(&mut self.padding[side], other.padding[side], &mut self.important, other.important, &mut bit);
                }
            }
        }
    };
}

properties! {
    display: Display, pre: bool, visible: bool, case: Case,
    color: u32, background: u32, border_color: u32,
    bold: bool, italic: bool, underline: bool, mono: bool, align: Align,
    size: Length, width: Length, max_width: Length, height: Length, line_height: Length,
    border: i32, radius: i32, flex: bool, column: bool, gap: Length,
}

#[derive(Clone, Copy)]
pub struct TextStyle {
    pub pre: bool,
    pub visible: bool,
    pub case: Case,
}

impl TextStyle {
    pub const INITIAL: Self = Self {
        pre: false,
        visible: true,
        case: Case::Normal,
    };

    pub fn inherit(self, style: Style) -> Self {
        Self {
            pre: style.pre.unwrap_or(self.pre),
            visible: style.visible.unwrap_or(self.visible),
            case: style.case.unwrap_or(self.case),
        }
    }
}

fn normalize(unit: u16) -> u16 {
    match unit {
        0 => 0xfffd,
        12 | 13 => 10,
        u => u,
    }
}

fn delim(units: &[u16], token: Token, ch: u8) -> bool {
    token.kind == Kind::Delim && units[token.start as usize] == u16::from(ch)
}

fn named(units: &[u16], token: Token, key: &str) -> bool {
    token.kind == Kind::Ident && name_of(units, token).input().eq_ignore_ascii_case(key)
}

fn name(units: &[u16], token: Token) -> String {
    let value = if token.kind == Kind::String {
        string_of(units, token)
    } else {
        name_of(units, token)
    };
    char::decode_utf16(value.input().code_units())
        .map(|c| c.unwrap_or(char::REPLACEMENT_CHARACTER))
        .collect()
}

// Fixed-point hundredths keep numeric parsing independent of the host libc.
// CSS dimensions are bounded before conversion into desktop coordinates.
fn number(units: &[u16], token: Token) -> Option<i32> {
    if !matches!(
        token.kind,
        Kind::Number | Kind::Dimension | Kind::Percentage
    ) {
        return None;
    }
    let (start, end) = token.number_range();
    let mut digits = &units[start..end];
    let mut sign = 1;
    if let Some(43 | 45) = digits.first() {
        if digits[0] == 45 {
            sign = -1;
        }
        digits = &digits[1..];
    }
    let mut value = 0;
    let mut decimals = None;
    for &unit in digits {
        match unit {
            46 if decimals.is_none() => decimals = Some(10),
            48..=57 => {
                let digit = (unit - 48) as i32;
                if let Some(scale) = &mut decimals {
                    value += *scale * digit;
                    *scale /= 10;
                } else {
                    value = (value * 10 + digit * 100).min(3276800);
                }
            }
            _ => return None,
        }
    }
    Some(sign * value)
}

fn round(n: i32) -> i32 {
    (n + 50 * n.signum()) / 100
}

fn length(units: &[u16], t: Token) -> Option<Length> {
    if named(units, t, "auto") {
        return Some(Length::Auto);
    }
    let n = number(units, t)?;
    match t.kind {
        Kind::Number if n == 0 => Some(Length::Px(0)),
        Kind::Percentage => Some(Length::Percent(round(n))),
        Kind::Dimension => {
            let unit = name_of(units, t);
            let is = |s| unit.input().eq_ignore_ascii_case(s);
            let px = if is("px") {
                round(n)
            } else if is("pt") {
                round(n * 4 / 3)
            } else if is("rem") {
                round(n * 16)
            } else if is("em") {
                return Some(Length::Em(n));
            } else if is("ch") || is("ex") {
                return Some(Length::Em(n / 2));
            } else {
                return None;
            };
            Some(Length::Px(px.clamp(-32768, 32768)))
        }
        _ => None,
    }
}

fn nonnegative(value: Length) -> bool {
    match value {
        Length::Auto => true,
        Length::Px(n) | Length::Em(n) | Length::Percent(n) => n >= 0,
    }
}

fn font_size(units: &[u16], token: Token) -> Option<Length> {
    if token.kind == Kind::Ident {
        return Some(match name(units, token).to_ascii_lowercase().as_str() {
            "xx-small" => Length::Px(9),
            "x-small" => Length::Px(10),
            "small" => Length::Px(13),
            "medium" => Length::Px(16),
            "large" => Length::Px(18),
            "x-large" => Length::Px(24),
            "xx-large" => Length::Px(32),
            "xxx-large" => Length::Px(48),
            "larger" => Length::Em(120),
            "smaller" => Length::Em(83),
            _ => return None,
        });
    }
    length(units, token).filter(|n| nonnegative(*n))
}

fn leading(units: &[u16], token: Token) -> Option<Length> {
    if named(units, token, "normal") {
        return Some(Length::Em(120));
    }
    if token.kind == Kind::Number {
        return Some(Length::Em(number(units, token)?)).filter(|n| nonnegative(*n));
    }
    length(units, token).filter(|n| nonnegative(*n) && *n != Length::Auto)
}

fn hexadecimal(text: &str) -> Option<u32> {
    let mut val = u32::from_str_radix(text, 16).ok()?;
    if text.len() == 8 {
        if val & 255 == 0 {
            return Some(TRANSPARENT);
        }
        val >>= 8;
    }
    if text.len() == 4 {
        if val & 15 == 0 {
            return Some(TRANSPARENT);
        }
        val >>= 4;
    }
    match text.len() {
        6 | 8 => Some(val),
        3 | 4 => Some((((val & 0xf00) << 8) | ((val & 0xf0) << 4) | (val & 15)) * 17),
        _ => None,
    }
}

fn hsl(hue: i32, sat: i32, light: i32) -> u32 {
    // All components except hue are hundredths of a percent.
    let c = (10000 - (2 * light - 10000).abs()) * sat / 10000;
    let h = hue.rem_euclid(36000);
    let x = c * (6000 - (h % 12000 - 6000).abs()) / 6000;
    let (r, g, b) = match h / 6000 {
        0 => (c, x, 0),
        1 => (x, c, 0),
        2 => (0, c, x),
        3 => (0, x, c),
        4 => (x, 0, c),
        _ => (c, 0, x),
    };
    let channel = |n: i32| ((n + light - c / 2) * 255 + 5000).clamp(0, 2550000) as u32 / 10000;
    channel(r) << 16 | channel(g) << 8 | channel(b)
}

fn color(units: &[u16], tokens: &[Token]) -> Option<u32> {
    const NAMES: &[(&str, u32)] = include!(concat!(env!("OUT_DIR"), "/colors.rs"));
    let first = *tokens.first()?;
    match first.kind {
        Kind::Hash if tokens.len() == 1 => hexadecimal(&name(units, first)),
        Kind::Ident if tokens.len() == 1 => {
            let key = name(units, first).to_ascii_lowercase();
            if key == "transparent" {
                return Some(TRANSPARENT);
            }
            let i = NAMES
                .binary_search_by_key(&key.as_str(), |&(k, _)| k)
                .ok()?;
            Some(NAMES[i].1)
        }
        Kind::Function if tokens.last()?.kind == Kind::CloseParen => {
            let func = name(units, first).to_ascii_lowercase();
            let list = &tokens[1..tokens.len() - 1];
            let (channels, alpha) = match list {
                [a, b, c] if b.has(flag::SPACE_BEFORE) && c.has(flag::SPACE_BEFORE) => {
                    ([a, b, c], None)
                }
                [a, b, c, slash, d]
                    if b.has(flag::SPACE_BEFORE)
                        && c.has(flag::SPACE_BEFORE)
                        && delim(units, *slash, b'/') =>
                {
                    ([a, b, c], Some(d))
                }
                [a, x, b, y, c] if x.kind == Kind::Comma && y.kind == Kind::Comma => {
                    ([a, b, c], None)
                }
                [a, x, b, y, c, z, d]
                    if x.kind == Kind::Comma && y.kind == Kind::Comma && z.kind == Kind::Comma =>
                {
                    ([a, b, c], Some(d))
                }
                _ => return None,
            };
            let [a, b, c] = channels.map(|t| *t);
            let value = match func.as_str() {
                "rgb" | "rgba" => {
                    let channel = |t: Token| {
                        let val = number(units, t)?;
                        match t.kind {
                            Kind::Number => Some(round(val).clamp(0, 255) as u32),
                            Kind::Percentage => {
                                Some(((val.clamp(0, 10000) * 255 + 5000) / 10000) as u32)
                            }
                            _ => None,
                        }
                    };
                    channel(a)? << 16 | channel(b)? << 8 | channel(c)?
                }
                "hsl" | "hsla"
                    if b.kind == Kind::Percentage
                        && c.kind == Kind::Percentage
                        && (a.kind == Kind::Number
                            || a.kind == Kind::Dimension
                                && name_of(units, a).input().eq_ignore_ascii_case("deg")) =>
                {
                    hsl(
                        number(units, a)?,
                        number(units, b)?.clamp(0, 10000),
                        number(units, c)?.clamp(0, 10000),
                    )
                }
                _ => return None,
            };
            if let Some(t) = alpha {
                if !matches!(t.kind, Kind::Number | Kind::Percentage) {
                    return None;
                }
                if number(units, *t)? <= 0 {
                    return Some(TRANSPARENT);
                }
            }
            Some(value)
        }
        _ => None,
    }
}

fn spacing(
    units: &[u16],
    tokens: &[Token],
    margin: bool,
    side: &str,
) -> Option<[Option<Length>; 4]> {
    if !(1..=4).contains(&tokens.len()) {
        return None;
    }
    let mut values = [None; 4];
    for (i, t) in tokens.iter().enumerate() {
        let n = length(units, *t)?;
        if !margin && (!nonnegative(n) || n == Length::Auto) {
            return None;
        }
        values[i] = Some(n);
    }
    let [a, b, c, d] = values;
    let mut out = [None; 4];
    match side {
        "" => out = [a, b.or(a), c.or(a), d.or(b).or(a)],
        "-inline" if tokens.len() <= 2 => {
            out[3] = a;
            out[1] = b.or(a);
        }
        "-block" if tokens.len() <= 2 => {
            out[0] = a;
            out[2] = b.or(a);
        }
        _ if tokens.len() != 1 => return None,
        "-top" | "-block-start" => out[0] = a,
        "-right" | "-inline-end" => out[1] = a,
        "-bottom" | "-block-end" => out[2] = a,
        "-left" | "-inline-start" => out[3] = a,
        _ => return None,
    }
    Some(out)
}

fn border_width(units: &[u16], token: Token) -> Option<i32> {
    if named(units, token, "thin") {
        return Some(1);
    }
    if named(units, token, "medium") {
        return Some(3);
    }
    if named(units, token, "thick") {
        return Some(5);
    }
    let n = length(units, token)?;
    match n {
        Length::Px(_) | Length::Em(_) if nonnegative(n) => Some(n.resolve(16, 16)),
        _ => None,
    }
}

fn weight(units: &[u16], t: Token) -> Option<bool> {
    if t.kind == Kind::Number {
        let n = number(units, t)?;
        return (100..=100000).contains(&n).then_some(n >= 60000);
    }
    if named(units, t, "normal") || named(units, t, "lighter") {
        Some(false)
    } else if named(units, t, "bold") || named(units, t, "bolder") {
        Some(true)
    } else {
        None
    }
}

fn family(units: &[u16], tokens: &[Token]) -> Option<bool> {
    for t in tokens {
        if !matches!(t.kind, Kind::Ident | Kind::String) {
            continue;
        }
        let word = name(units, *t).to_ascii_lowercase();
        if word.contains("mono") || word.starts_with("courier") || word == "consolas" {
            return Some(true);
        }
        if matches!(
            word.as_str(),
            "system-ui" | "serif" | "sans-serif" | "arial" | "helvetica" | "ui-sans-serif"
        ) {
            return Some(false);
        }
    }
    None
}
impl Style {
    // Parse into an isolated rule. Invalid shorthand never partially updates
    // a property and never changes an earlier declaration's importance.
    fn property(&mut self, units: &[u16], key: &str, tokens: &[Token]) -> Option<()> {
        let first = *tokens.first()?;
        let one = tokens.len() == 1;
        let is = |s| one && named(units, first, s);
        let dimension = || length(units, first).filter(|n| one && nonnegative(*n));
        match key {
            "display" => {
                self.display = Some(if is("none") {
                    Display::Hidden
                } else if is("inline") || is("contents") || is("inline-block") || is("inline-flex")
                {
                    Display::Inline
                } else if is("block") || is("grid") || is("flex") || is("flow-root") {
                    Display::Block
                } else {
                    return None;
                });
                self.flex = Some(is("flex") || is("inline-flex"));
            }
            "white-space" => {
                let pre = is("pre") || is("pre-wrap") || is("break-spaces");
                if !pre && !is("normal") && !is("nowrap") {
                    return None;
                }
                self.pre = Some(pre);
            }
            "visibility" if is("visible") || is("hidden") || is("collapse") => {
                self.visible = Some(is("visible"))
            }
            "text-transform" => {
                self.case = Some(if is("uppercase") {
                    Case::Upper
                } else if is("lowercase") {
                    Case::Lower
                } else if is("none") {
                    Case::Normal
                } else {
                    return None;
                });
            }
            "text-align" => {
                self.align = Some(if is("left") || is("start") || is("justify") {
                    Align::Left
                } else if is("center") {
                    Align::Center
                } else if is("right") || is("end") {
                    Align::Right
                } else {
                    return None;
                });
            }
            "text-decoration" | "text-decoration-line" => {
                if tokens.iter().any(|t| named(units, *t, "underline")) {
                    self.underline = Some(true);
                } else if is("none") {
                    self.underline = Some(false);
                }
            }
            "color" => self.color = color(units, tokens),
            "background-color" => self.background = color(units, tokens),
            "background" => {
                self.background = if is("none") {
                    Some(TRANSPARENT)
                } else {
                    color(units, tokens)
                }
            }
            "border-color" => self.border_color = color(units, tokens),
            "border-width" if one => self.border = border_width(units, first),
            "border-style" if is("none") || is("hidden") => self.border = Some(0),
            "border" => {
                let mut i = 0;
                let mut line = None;
                while i < tokens.len() {
                    let t = tokens[i];
                    if named(units, t, "none") || named(units, t, "hidden") {
                        if line.is_some() {
                            return None;
                        }
                        line = Some(false);
                    } else if named(units, t, "solid")
                        || named(units, t, "dashed")
                        || named(units, t, "dotted")
                        || named(units, t, "double")
                    {
                        if line.is_some() {
                            return None;
                        }
                        line = Some(true);
                    } else if let Some(value) = border_width(units, t) {
                        if self.border.replace(value).is_some() {
                            return None;
                        }
                    } else {
                        let mut end = i + 1;
                        if t.kind == Kind::Function {
                            end += tokens[end..]
                                .iter()
                                .position(|t| t.kind == Kind::CloseParen)?
                                + 1;
                        }
                        if self
                            .border_color
                            .replace(color(units, &tokens[i..end])?)
                            .is_some()
                        {
                            return None;
                        }
                        i = end;
                        continue;
                    }
                    i += 1;
                }
                self.border = Some(if line == Some(true) {
                    self.border.unwrap_or(3)
                } else {
                    0
                });
            }
            "border-radius" if one => {
                let n = dimension()?;
                if n == Length::Auto {
                    return None;
                }
                self.radius = Some(n.resolve(100, 16));
            }
            "font-size" if one => self.size = font_size(units, first),
            "font-weight" if one => self.bold = weight(units, first),
            "font-style" if is("italic") || is("oblique") || is("normal") => {
                self.italic = Some(!is("normal"))
            }
            "font-family" => self.mono = family(units, tokens),
            "font" => {
                let mut i = 0;
                self.bold = Some(false);
                self.italic = Some(false);
                while i < tokens.len() {
                    let t = tokens[i];
                    i += 1;
                    if let Some(size) = font_size(units, t) {
                        self.size = Some(size);
                        break;
                    }
                    if named(units, t, "italic") || named(units, t, "oblique") {
                        self.italic = Some(true);
                    } else if !named(units, t, "normal") {
                        self.bold = Some(weight(units, t)?);
                    }
                }
                self.size?;
                if let Some(slash) = tokens.get(i)
                    && delim(units, *slash, b'/')
                {
                    self.line_height = Some(leading(units, *tokens.get(i + 1)?)?);
                    i += 2;
                }
                if i == tokens.len() {
                    return None;
                }
                self.mono = family(units, &tokens[i..]);
            }
            "line-height" if one => self.line_height = leading(units, first),
            "width" | "inline-size" => self.width = dimension(),
            "max-width" | "max-inline-size" => self.max_width = dimension(),
            "height" | "block-size" => self.height = dimension(),
            "gap" | "column-gap" => self.gap = dimension().filter(|n| *n != Length::Auto),
            "flex-direction" if is("column") || is("row") => self.column = Some(is("column")),
            _ if key.starts_with("margin") => {
                self.margin = spacing(units, tokens, true, &key[6..])?
            }
            _ if key.starts_with("padding") => {
                self.padding = spacing(units, tokens, false, &key[7..])?
            }
            _ => return None,
        }
        Some(())
    }

    pub fn parse(input: Utf16View<'_>) -> Self {
        Self::compute(&input.code_units().map(normalize).collect::<Vec<_>>(), &[])
    }

    pub fn from_str(text: &str) -> Style {
        Self::compute(&text.encode_utf16().map(normalize).collect::<Vec<_>>(), &[])
    }

    fn compute(units: &[u16], vars: &[Variable]) -> Self {
        let mut style = Style::default();
        declarations(units, |tokens| {
            let Some((mut key, values, important)) = declaration(units, tokens) else {
                return;
            };
            if key.starts_with("--") {
                return;
            }
            key.make_ascii_lowercase();
            let mut next = Style::default();
            if important {
                next.important = u64::MAX;
            }
            let mut expanded = Value::default();
            let (source, values) = if values.iter().any(|t| is_var(units, *t)) {
                if expanded.expand(units, values, vars, &mut 16).is_none() {
                    return;
                }
                (&expanded.units[..], &expanded.tokens[..])
            } else {
                (units, values)
            };
            if next.property(source, &key, values).is_some() {
                style.merge(next);
            }
        });
        style
    }
}

const MAX_DECLARATION: usize = 64;

fn declarations(units: &[u16], mut visit: impl FnMut(&[Token])) {
    let mut lexer = Lexer::new(units);
    let mut tokens = Vec::new();
    let mut closers = Vec::new();
    loop {
        let token = lexer.next();
        if token.kind == Kind::EndOfFile || token.kind == Kind::Semicolon && closers.is_empty() {
            if tokens.len() <= MAX_DECLARATION {
                visit(&tokens);
            }
            if token.kind == Kind::EndOfFile {
                break;
            }
            tokens.clear();
            continue;
        }
        if let Some(closer) = token.kind.closer() {
            closers.push(closer);
        } else if closers.last() == Some(&token.kind) {
            closers.pop();
        }
        if tokens.len() <= MAX_DECLARATION {
            tokens.push(token);
        }
    }
}

fn declaration<'a>(units: &[u16], tokens: &'a [Token]) -> Option<(String, &'a [Token], bool)> {
    if tokens.len() < 3 || tokens[0].kind != Kind::Ident || tokens[1].kind != Kind::Colon {
        return None;
    }
    let key = name(units, tokens[0]);
    let values = &tokens[2..];
    if let [rest @ .., bang, important] = values
        && delim(units, *bang, b'!')
        && named(units, *important, "important")
    {
        Some((key, rest, true))
    } else {
        Some((key, values, false))
    }
}

fn is_var(units: &[u16], token: Token) -> bool {
    token.kind == Kind::Function && name_of(units, token).input().eq_ignore_ascii_case("var")
}

// Copy complete tokens, including dimension unit offsets. No concatenated
// text is re-lexed, so var(--n)px cannot become a new dimension or inject
// an additional property. Bound both expansion work and the resulting size.
#[derive(Default)]
struct Value {
    units: Vec<u16>,
    tokens: Vec<Token>,
}

impl Value {
    fn push(&mut self, units: &[u16], mut token: Token) -> Option<()> {
        let raw = &units[token.start as usize..token.end as usize];
        if self.tokens.len() >= MAX_DECLARATION || self.units.len() + raw.len() > 4096 {
            return None;
        }
        let offset = self.units.len() as u32;
        if (token.start..=token.end).contains(&token.part) {
            token.part = offset + (token.part - token.start);
        }
        self.units.extend_from_slice(raw);
        token.start = offset;
        token.end = self.units.len() as u32;
        self.tokens.push(token);
        Some(())
    }

    fn expand(
        &mut self,
        units: &[u16],
        mut tokens: &[Token],
        vars: &[Variable],
        steps: &mut usize,
    ) -> Option<()> {
        while let [first, rest @ ..] = tokens {
            tokens = rest;
            if !is_var(units, *first) {
                self.push(units, *first)?;
                continue;
            }
            *steps = steps.checked_sub(1)?;
            let ident = *tokens.first()?;
            if ident.kind != Kind::Ident {
                return None;
            }
            let key = name(units, ident);
            if !key.starts_with("--") {
                return None;
            }
            let mut depth = 0usize;
            let end = tokens.iter().position(|t| {
                if matches!(t.kind, Kind::OpenParen | Kind::Function) {
                    depth += 1;
                } else if t.kind == Kind::CloseParen {
                    if depth == 0 {
                        return true;
                    }
                    depth -= 1;
                }
                false
            })?;
            let group = &tokens[1..end];
            if !group.is_empty() && group[0].kind != Kind::Comma {
                return None;
            }
            let start = self.tokens.len();
            if let Some(Variable { value, .. }) = vars.iter().find(|v| v.key == key) {
                self.expand(&value.units, &value.tokens, vars, steps)?;
            } else {
                self.expand(units, group.get(1..)?, vars, steps)?;
            }
            if first.has(flag::SPACE_BEFORE)
                && let Some(t) = self.tokens.get_mut(start)
            {
                t.flags |= flag::SPACE_BEFORE;
            }
            tokens = &tokens[end + 1..];
        }
        Some(())
    }
}

struct Variable {
    key: String,
    important: bool,
    value: Value,
}

#[derive(Default)]
pub struct Element {
    pub tag: TagId,
    pub id: Box<str>,
    pub classes: Box<str>,
}

#[derive(Default)]
struct Compound {
    tag: Option<TagId>,
    id: Option<String>,
    classes: Vec<String>,
    // True for a '>' combinator immediately to the left of this compound.
    child: bool,
}

impl Compound {
    fn matches(&self, element: &Element) -> bool {
        self.tag.is_none_or(|tag| tag == element.tag)
            && self.id.as_ref().is_none_or(|id| *element.id == **id)
            && self.classes.iter().all(|class| {
                element
                    .classes
                    .split_ascii_whitespace()
                    .any(|word| word == class)
            })
    }
}

struct Selector {
    parts: Vec<Compound>,
    specificity: (u8, u8, u8),
}

impl Selector {
    fn parse(units: &[u16], tokens: &[Token]) -> Option<Self> {
        if tokens.len() > 64 || tokens.is_empty() {
            return None;
        }
        let mut parts = Vec::new();
        let mut specificity = (0, 0, 0);
        let mut i = 0;
        while i < tokens.len() {
            if parts.len() >= 8 {
                return None;
            }
            let mut simple = Compound::default();
            if i > 0 {
                if delim(units, tokens[i], b'>') {
                    i += 1;
                    simple.child = true;
                } else if !tokens[i].has(flag::SPACE_BEFORE) {
                    return None;
                }
            }
            let first = i;
            let t = *tokens.get(i)?;
            if t.kind == Kind::Ident {
                let tag = TagId::for_name(&name(units, t).to_ascii_lowercase());
                if tag == TagId::UNKNOWN {
                    return None;
                }
                simple.tag = Some(tag);
                specificity.2 += 1;
                i += 1;
            } else if delim(units, t, b'*') {
                i += 1;
            }
            while let Some(&t) = tokens.get(i) {
                if (i != first && t.has(flag::SPACE_BEFORE)) || delim(units, t, b'>') {
                    break;
                }
                if t.kind == Kind::Hash && t.has(flag::ID) {
                    let id = name(units, t);
                    if simple.id.as_ref().is_some_and(|other| *other != id) {
                        return None;
                    }
                    simple.id = Some(id);
                    specificity.0 += 1;
                } else if delim(units, t, b'.') || t.kind == Kind::Colon {
                    i += 1;
                    let ident = *tokens.get(i)?;
                    if ident.kind != Kind::Ident || ident.has(flag::SPACE_BEFORE) {
                        return None;
                    }
                    if t.kind == Kind::Colon {
                        let html = TagId::for_name("html");
                        if !named(units, ident, "root") || simple.tag.is_some_and(|tag| tag != html)
                        {
                            return None;
                        }
                        simple.tag = Some(html);
                    } else {
                        simple.classes.push(name(units, ident));
                    }
                    specificity.1 += 1;
                } else {
                    return None;
                }
                i += 1;
            }
            if first == i {
                return None;
            }
            parts.push(simple);
        }
        Some(Self { parts, specificity })
    }

    // Track all matching ancestor paths in one byte. This matters for
    // "main > div p" where a closer div may fail the direct parent test.
    // No recursion, repeated tree searches or exponential backtracking.
    fn matches<'a, I: Iterator<Item = &'a Element>>(
        &self,
        element: &Element,
        ancestors: impl FnOnce() -> I,
    ) -> bool {
        let last = self.parts.len() - 1;
        if !self.parts[last].matches(element) {
            return false;
        }
        if last == 0 {
            return true;
        }
        let mut active = 1u8 << last;
        for parent in ancestors().take(64) {
            let mut next = 0;
            while active != 0 {
                let i = active.trailing_zeros() as usize;
                active &= active - 1;
                if !self.parts[i].child {
                    next |= 1 << i;
                }
                if self.parts[i - 1].matches(parent) {
                    if i == 1 {
                        return true;
                    }
                    next |= 1 << (i - 1);
                }
            }
            if next == 0 {
                return false;
            }
            active = next;
        }
        false
    }
}

// A bounded screen-media subset for responsive pages. Unsupported media,
// conditions and malformed query alternatives never select their rule block.
fn matches_media(units: &[u16], header: &[Token], width: i32) -> bool {
    let Some((at, tokens)) = header.split_first() else {
        return false;
    };
    if width == 0
        || at.kind != Kind::AtKeyword
        || !name_of(units, *at).input().eq_ignore_ascii_case("media")
    {
        return false;
    }
    tokens
        .split(|t| t.kind == Kind::Comma)
        .any(|part| media_query(units, part, width).unwrap_or(false))
}

fn media_query(units: &[u16], mut query: &[Token], width: i32) -> Option<bool> {
    let starts = |q: &[Token], word| q.first().is_some_and(|t| named(units, *t, word));
    let negate = starts(query, "not");
    if negate || starts(query, "only") {
        query = &query[1..];
    }
    let mut matched = true;
    let mut conjunction = false;
    if query.first()?.kind == Kind::Ident {
        matched = starts(query, "screen") || starts(query, "all");
        query = &query[1..];
        conjunction = true;
    }
    while !query.is_empty() {
        if conjunction {
            if !starts(query, "and") {
                return None;
            }
            query = &query[1..];
        }
        let [open, feature, colon, value, close, rest @ ..] = query else {
            return None;
        };
        if open.kind != Kind::OpenParen
            || close.kind != Kind::CloseParen
            || colon.kind != Kind::Colon
        {
            return None;
        }
        let n = length(units, *value)?;
        if !matches!(n, Length::Px(_) | Length::Em(_)) || !nonnegative(n) {
            return None;
        }
        let px = n.resolve(0, 16);
        matched &= if named(units, *feature, "min-width") {
            width >= px
        } else if named(units, *feature, "max-width") {
            width <= px
        } else if named(units, *feature, "width") {
            width == px
        } else {
            return None;
        };
        conjunction = true;
        query = rest;
    }
    Some(matched != negate)
}

#[derive(Default)]
pub struct Sheet {
    rules: Vec<(Selector, Style)>,
    variables: Vec<Variable>,
    deferred: Vec<(core::ops::Range<usize>, Vec<u16>)>,
    viewport: i32,
}

impl Sheet {
    pub fn set_viewport(&mut self, width: i32) {
        self.viewport = width.clamp(0, 1920);
    }

    const MAX_RULES: usize = 512;
    const MAX_HEADER: usize = 256;

    pub fn extend(&mut self, text: &str) {
        let units: Vec<u16> = text.encode_utf16().map(normalize).collect();
        self.extend_units(&units, 0);
    }

    // Only :root constants are shared between stylesheet rules. Snapshot
    // declarations using var() until all sheets have been read, so forward
    // references also work across linked and embedded sheets.
    fn define(&mut self, units: &[u16], tokens: &[Token]) {
        let Some((key, values, important)) = declaration(units, tokens) else {
            return;
        };
        if !key.starts_with("--") || key.len() > 128 || values.is_empty() {
            return;
        }
        let mut value = Value::default();
        for &t in values {
            if value.push(units, t).is_none() {
                return;
            }
        }
        let incoming = Variable {
            key,
            important,
            value,
        };
        if let Some(existing) = self.variables.iter_mut().find(|v| v.key == incoming.key) {
            if important || !existing.important {
                *existing = incoming;
            }
        } else if self.variables.len() < 64 {
            self.variables.push(incoming);
        }
    }

    fn extend_units(&mut self, units: &[u16], nesting: usize) {
        let mut lexer = Lexer::new(units);
        let mut header = Vec::new();
        let mut depth = 0;
        let mut start = 0;
        let mut has_vars = false;
        while self.rules.len() < Self::MAX_RULES {
            let token = lexer.next();
            match token.kind {
                Kind::EndOfFile => break,
                Kind::OpenCurly => {
                    if depth == 0 {
                        start = token.end as usize;
                        has_vars = false;
                    }
                    depth += 1;
                }
                Kind::CloseCurly if depth > 0 => {
                    depth -= 1;
                    if depth != 0 {
                        continue;
                    }
                    if header.len() <= Self::MAX_HEADER
                        && nesting < 8
                        && matches_media(units, &header, self.viewport)
                    {
                        self.extend_units(&units[start..token.start as usize], nesting + 1);
                    } else if header.len() <= Self::MAX_HEADER {
                        let selectors = header
                            .split(|t: &Token| t.kind == Kind::Comma)
                            .map(|group| Selector::parse(units, group))
                            .collect::<Option<Vec<_>>>();
                        if let Some(selectors) = selectors {
                            let body = &units[start..token.start as usize];
                            if let [colon, root] = &header[..]
                                && colon.kind == Kind::Colon
                                && named(units, *root, "root")
                            {
                                declarations(body, |tokens| self.define(body, tokens));
                            }
                            let first = self.rules.len();
                            let room = Self::MAX_RULES - first;
                            let declarations = if has_vars {
                                self.deferred.push((
                                    first..first + room.min(selectors.len()),
                                    body.to_vec(),
                                ));
                                Style::default()
                            } else {
                                Style::compute(body, &[])
                            };
                            self.rules.extend(
                                selectors
                                    .into_iter()
                                    .take(room)
                                    .map(|sel| (sel, declarations)),
                            );
                        }
                    }
                    header.clear();
                }
                Kind::Semicolon if depth == 0 => header.clear(),
                Kind::Function if depth == 1 && is_var(units, token) => has_vars = true,
                _ if depth == 0 && header.len() <= Self::MAX_HEADER => header.push(token),
                _ => {}
            }
        }
    }

    pub fn order(&mut self) {
        for (range, source) in self.deferred.drain(..) {
            let computed = Style::compute(&source, &self.variables);
            for (_, style) in &mut self.rules[range] {
                *style = computed;
            }
        }
        self.rules.sort_by_key(|(selector, _)| selector.specificity);
    }

    #[allow(dead_code)]
    pub fn cascade(&self, element: &Element, inline: Style) -> Style {
        self.cascade_with(element, inline, core::iter::empty)
    }

    pub fn cascade_with<'a, I: Iterator<Item = &'a Element>>(
        &self,
        element: &Element,
        inline: Style,
        ancestors: impl Fn() -> I,
    ) -> Style {
        let mut result = Style::default();
        for (selector, rule) in &self.rules {
            if selector.matches(element, &ancestors) {
                result.merge(*rule);
            }
        }
        result.merge(inline);
        result
    }
}

impl Element {
    pub fn matches(&self, selector: &str) -> bool {
        let units: Vec<u16> = selector.encode_utf16().map(normalize).collect();
        let mut lexer = Lexer::new(&units);
        let mut tokens = Vec::new();
        loop {
            let token = lexer.next();
            if token.kind == Kind::EndOfFile {
                break;
            }
            if tokens.len() >= Sheet::MAX_HEADER {
                return false;
            }
            tokens.push(token);
        }
        tokens.split(|t| t.kind == Kind::Comma).any(|group| {
            Selector::parse(&units, group).is_some_and(|s| s.matches(self, core::iter::empty))
        })
    }
}
