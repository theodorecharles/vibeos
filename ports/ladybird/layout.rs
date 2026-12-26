//! Layout of the tree produced by LibWeb. Coordinates are physical viewport
//! pixels. Inline runs wait for their line height and horizontal alignment,
//! then stream into the display list. A block's background is emitted before
//! its children and its final height is filled in when the block closes.

use super::{Document, Flow, Kind, Node, TreeNode, forms, handle, lady_link};
use crate::known_names::tag_id;
use crate::prelude::*;
use crate::style::{Align, Case, Display, Length, TRANSPARENT, TextStyle};

const RECT: u8 = 1;
const TEXT: u8 = 2;
const IMAGE: u8 = 3;
const FIELD: u8 = 4;
const LINK: u8 = 5;
const END: u8 = 6;
const HEADER: usize = 40;
const MAX_HEIGHT: i32 = 1_000_000;
// Document::lady_page prepends up to 32 resource records.
const MAX_RECORDS: usize = 14_000 - 32;
const MAX_TEXT: usize = 128 * 1024;
const MAX_DEPTH: usize = 64;
const BOLD: u8 = 1;
const ITALIC: u8 = 2;
const UNDERLINE: u8 = 4;
const MONO: u8 = 8;
const SPACE: u8 = 16;
const NEWLINE: u8 = 32;

macro_rules! is {
    ($node:expr, $($tag:tt),+) => {
        false $(|| $node.element.tag == tag_id!($tag))+
    };
}

// Keep in sync with the kernel's proportional text metrics.
fn advance(ch: char, size: i32, mono: bool) -> i32 {
    let units = match ch {
        '\u{0300}'..='\u{036f}'
        | '\u{200b}'..='\u{200f}'
        | '\u{202a}'..='\u{202e}'
        | '\u{2060}'..='\u{206f}'
        | '\u{fe00}'..='\u{fe0f}'
        | '\u{feff}' => return 0,
        _ if mono => 8,
        ' ' | '\u{00a0}' | '!' | '\'' | '.' | ',' | ':' | ';' | 'I' | 'i' | 'j' | 'l' | '|'
        | '`' => 4,
        '(' | ')' | '[' | ']' | '{' | '}' | 'f' | 't' => 6,
        'M' | 'W' | 'm' | 'w' | '@' | '%' => 10,
        _ => 8,
    };
    (size * units + 6) / 12
}

fn length(value: Option<Length>, reference: i32, font: i32, zoom: i32, default: i32) -> i32 {
    match value {
        None | Some(Length::Auto) => default,
        Some(Length::Px(px)) => px.clamp(0, 16384) * zoom,
        Some(v) => v.resolve(reference, font).max(0),
    }
}

#[derive(Clone, Copy)]
struct Font {
    text: TextStyle,
    align: Align,
    size: i32,
    leading: Option<Length>,
    fg: u32,
    bg: u32,
    flags: u8,
    link: u16,
    action: u32,
}

impl Font {
    fn initial(zoom: i32) -> Self {
        Self {
            text: TextStyle::INITIAL,
            align: Align::Left,
            size: 15 * zoom,
            leading: None,
            fg: 0x1c293b,
            bg: TRANSPARENT,
            flags: 0,
            link: 0,
            action: 0,
        }
    }

    fn inherit(mut self, node: &Node, zoom: i32, block: bool) -> Self {
        let s = &node.style;
        self.text = self.text.inherit(*s);
        let scale = if is!(node, "h1") {
            200
        } else if is!(node, "h2") {
            150
        } else if is!(node, "h3", "big") {
            120
        } else if is!(node, "small", "sup", "sub", "h5", "h6") {
            85
        } else {
            100
        };
        self.size =
            length(s.size, self.size, self.size, zoom, self.size * scale / 100).clamp(8, 64);
        self.leading = s.line_height.or(self.leading);
        if is!(node, "center", "th") {
            self.align = Align::Center;
        }
        self.align = s.align.unwrap_or(self.align);
        let anchor = !node.href.is_empty();
        self.fg = s.color.unwrap_or(if anchor { 0x145caf } else { self.fg });
        self.bg = if block {
            TRANSPARENT
        } else {
            s.background.unwrap_or(if is!(node, "mark") {
                0xffec99
            } else if is!(node, "code", "kbd", "samp") {
                0xeff3f7
            } else {
                self.bg
            })
        };
        for (flag, override_value, default_on) in [
            (
                BOLD,
                s.bold,
                node.heading || is!(node, "strong", "b", "th", "dt"),
            ),
            (ITALIC, s.italic, is!(node, "em", "i", "cite", "var")),
            (UNDERLINE, s.underline, anchor || is!(node, "u", "ins")),
            (MONO, s.mono, is!(node, "pre", "code", "kbd", "samp", "tt")),
        ] {
            if override_value.unwrap_or(default_on || self.flags & flag != 0) {
                self.flags |= flag;
            } else {
                self.flags &= !flag;
            }
        }
        self
    }

    fn line_height(self, zoom: i32) -> i32 {
        length(self.leading, self.size, self.size, zoom, self.size * 7 / 5).clamp(self.size, 512)
    }

    fn advance(self, ch: char) -> i32 {
        advance(ch, self.size, self.flags & MONO != 0)
    }

    fn normalized(self, source: &str) -> String {
        let mut text = String::with_capacity(source.len());
        for ch in source.chars() {
            match ch {
                '\n' | '\r' if self.text.pre => text.push('\n'),
                '\t' if self.text.pre => text.push_str("    "),
                '\n' | '\r' | '\t' | '\x0c' => text.push(' '),
                _ if ch.is_control() => {}
                _ => match self.text.case {
                    Case::Normal => text.push(ch),
                    Case::Upper => text.extend(ch.to_uppercase()),
                    Case::Lower => text.extend(ch.to_lowercase()),
                },
            }
        }
        text
    }
}

#[derive(Clone, Copy, Default)]
struct Command {
    kind: u8,
    flags: u8,
    font: u8,
    radius: u8,
    x: i32,
    y: i32,
    w: i32,
    h: i32,
    fg: u32,
    bg: u32,
    link: u16,
    id: u16,
    action: u32,
}

impl Command {
    fn inline(kind: u8, style: Font, w: i32, h: i32) -> Self {
        Self {
            kind,
            w,
            h,
            flags: style.flags,
            font: style.size as u8,
            fg: style.fg,
            bg: style.bg,
            link: style.link,
            action: style.action,
            ..Self::default()
        }
    }
}

struct Page<'a> {
    doc: &'a Document,
    address: &'a str,
    base: &'a str,
    zoom: i32,
    data: Vec<u8>,
    limit: usize,
    count: usize,
    fields: u16,
    links: u16,
    text_bytes: usize,
    newline: bool,
    full: bool,
}

impl Page<'_> {
    fn collapsed(&self, id: TreeNode) -> bool {
        let node = &self.doc[id];
        matches!(node.flow, Flow::Hidden | Flow::Base)
            || (is!(node, "input") && forms::dimensions(self.doc, id, 15) == Some((0, 0)))
    }

    // display:none has no visual box, but successful controls in the
    // subtree still contribute to a submission in DOM order.
    fn hidden_fields(&mut self, dst: &mut Block, id: TreeNode, font: Font, depth: usize) {
        let node = &self.doc[id];
        if depth >= MAX_DEPTH
            || self.fields >= 64
            || !matches!(node.kind, Kind::Element)
            || is!(
                node, "template", "head", "script", "style", "iframe", "noembed", "noframes"
            )
        {
            return;
        }
        if is!(node, "input", "button", "select", "textarea") {
            self.field(dst, id, font, (0, 0));
        } else {
            for &child in &node.children {
                self.hidden_fields(dst, child, font, depth + 1);
            }
        }
    }

    // Compact, alignment-independent framing. The kernel checks all fields
    // again before they can affect the desktop or its hit tests.
    fn push(&mut self, mut cmd: Command, payload: &[u8]) -> Option<usize> {
        if cmd.kind != END
            && (self.full
                || cmd.y >= MAX_HEIGHT
                || self.count + 1 >= MAX_RECORDS
                || self.data.len() + HEADER * 2 + payload.len() > self.limit)
        {
            self.full = true;
            return None;
        }
        if cmd.kind == TEXT {
            if self.text_bytes == 0 {
                cmd.flags &= !(SPACE | NEWLINE);
            } else if self.newline {
                cmd.flags = (cmd.flags & !SPACE) | NEWLINE;
            }
            let extra = payload.len() + usize::from(cmd.flags & (SPACE | NEWLINE) != 0);
            if self.text_bytes + extra > MAX_TEXT {
                self.full = true;
                return None;
            }
            self.newline = false;
            self.text_bytes += extra;
        }
        let pos = self.data.len();
        self.data
            .extend_from_slice(&[cmd.kind, cmd.flags, cmd.font, cmd.radius]);
        for v in [cmd.x, cmd.y, cmd.w, cmd.h] {
            self.data.extend_from_slice(&v.to_le_bytes());
        }
        self.data.extend_from_slice(&cmd.fg.to_le_bytes());
        self.data.extend_from_slice(&cmd.bg.to_le_bytes());
        self.data.extend_from_slice(&cmd.link.to_le_bytes());
        self.data.extend_from_slice(&cmd.id.to_le_bytes());
        self.data.extend_from_slice(&cmd.action.to_le_bytes());
        self.data
            .extend_from_slice(&(payload.len() as u32).to_le_bytes());
        debug_assert_eq!(self.data.len() - pos, HEADER);
        self.data.extend_from_slice(payload);
        self.count += 1;
        Some(pos)
    }

    fn set_height(&mut self, pos: usize, height: i32) {
        self.data[pos + 16..pos + 20].copy_from_slice(&height.clamp(0, MAX_HEIGHT).to_le_bytes());
    }
}

struct Fragment {
    command: Command,
    bytes: Vec<u8>,
}

// The line keeps a deferred space between runs, even across element
// boundaries. Wrapping consumes its width but preserves it for copying.
struct Block {
    x: i32,
    y: i32,
    width: i32,
    used: i32,
    height: i32,
    margin: i32,
    space: i32,
    align: Align,
    line: Vec<Fragment>,
    number: usize,
}

impl Block {
    fn new(x: i32, y: i32, width: i32, align: Align) -> Self {
        Self {
            x,
            y,
            width: width.max(1),
            used: 0,
            height: 0,
            margin: 0,
            space: 0,
            align,
            line: Vec::new(),
            number: 0,
        }
    }

    fn flush(&mut self, page: &mut Page, min_height: i32) {
        let height = self.height.max(min_height);
        if height != 0 || !self.line.is_empty() {
            let extra = (self.width - self.used).max(0);
            let shift = match self.align {
                Align::Left => 0,
                Align::Center => extra / 2,
                Align::Right => extra,
            };
            self.y = (self.y + self.margin).min(MAX_HEIGHT);
            self.margin = 0;
            for mut item in self.line.drain(..) {
                let cmd = &mut item.command;
                cmd.x += self.x + shift;
                cmd.y = self.y + (height - cmd.h) / 2;
                page.push(*cmd, &item.bytes);
            }
            self.y = (self.y + height).min(MAX_HEIGHT);
        }
        self.height = 0;
        self.used = 0;
        self.space = 0;
    }

    fn insert(&mut self, page: &mut Page, mut command: Command, bytes: &[u8], line_height: i32) {
        let space = self.space > 0;
        if self.used + self.space + command.w > self.width && !self.line.is_empty() {
            self.flush(page, 0);
        }
        self.height = self.height.max(line_height).max(command.h);
        let x = self.used + self.space;
        command.x = x;
        self.used = x + command.w;
        // Merge compatible neighbours into one run. A 100kB article can
        // otherwise issue a separate 40-byte command for every word.
        if command.kind == TEXT
            && let Some(last) = self.line.last_mut()
        {
            let c = &mut last.command;
            if c.kind == TEXT
                && c.fg == command.fg
                && c.bg == command.bg
                && c.font == command.font
                && (c.flags & !SPACE) == command.flags
                && c.link == command.link
                && c.action == command.action
                && (!space || self.space == advance(' ', c.font as i32, c.flags & MONO != 0))
            {
                if space {
                    last.bytes.push(b' ');
                }
                last.bytes.extend_from_slice(bytes);
                c.w += self.space + command.w;
                self.space = 0;
                return;
            }
        }
        if space {
            command.flags |= SPACE;
        }
        self.space = 0;
        self.line.push(Fragment {
            command,
            bytes: bytes.to_vec(),
        });
    }

    fn text(&mut self, page: &mut Page, source: &str, style: Font) {
        if !style.text.visible || style.fg == TRANSPARENT {
            return;
        }
        let normalized = style.normalized(source);
        let height = style.line_height(page.zoom);
        if style.text.pre {
            for (i, line) in normalized.split('\n').enumerate() {
                if i != 0 {
                    self.flush(page, height);
                    page.newline = true;
                }
                self.word(page, line, style, height);
            }
        } else {
            for (i, token) in normalized.split(' ').enumerate() {
                if i != 0 && !self.line.is_empty() {
                    self.space = style.advance(' ');
                }
                self.word(page, token, style, height);
            }
        }
    }

    fn word(&mut self, page: &mut Page, token: &str, style: Font, height: i32) {
        // Work only on scalar boundaries. Split otherwise unbreakable URLs
        // and long tokens rather than letting them overflow the viewport.
        let mut start = 0;
        let mut w = 0;
        for (i, ch) in token.char_indices() {
            if page.full {
                return;
            }
            let width = style.advance(ch);
            if w != 0 && w + width > self.width {
                let cmd = Command::inline(TEXT, style, w, style.size);
                self.insert(page, cmd, &token.as_bytes()[start..i], height);
                start = i;
                w = 0;
            }
            w += width;
        }
        if start < token.len() && w > 0 {
            let cmd = Command::inline(TEXT, style, w, style.size);
            self.insert(page, cmd, &token.as_bytes()[start..], height);
        }
    }
}

// Margins, border box and content box for a non-replaced block. Adjacent
// vertical margins collapse to the larger amount. Keep even nested boxes
// inside the containing width when the viewport shrinks or zoom increases.
struct BoxModel {
    margins: [i32; 4],
    edges: [i32; 4],
    outer: i32,
    minimum: i32,
    background: u32,
    stroke: u32,
    border: i32,
    radius: u8,
}

impl BoxModel {
    fn for_node(node: &Node, available: i32, font: Font, zoom: i32) -> Self {
        let style = &node.style;
        let em = font.size;
        let mut margins = [0; 4];
        let mut padding = [0; 4];
        let mut bg = TRANSPARENT;
        let mut stroke = 0xcbd6e2;
        let mut border = 0;
        if is!(node, "body") {
            margins = [12 * zoom; 4];
        } else if node.heading {
            margins = [em * 2 / 3, 0, em / 3, 0];
        } else if is!(node, "p", "dl", "table", "figure", "ul", "ol", "fieldset") {
            margins = [em * 2 / 3, 0, em * 2 / 3, 0];
            if is!(node, "ul", "ol") {
                padding[3] = em * 2;
            }
        } else if is!(node, "pre", "blockquote") {
            margins = [em * 2 / 3, 0, em * 2 / 3, 0];
            padding = [em * 2 / 3; 4];
            bg = 0xf1f5fa;
        } else if is!(node, "dd") {
            padding[3] = em * 2;
        } else if is!(node, "li") {
            margins = [em / 5, 0, em / 5, 0];
        } else if is!(node, "td", "th") {
            padding = [em / 3, em / 2, em / 3, em / 2];
            border = 1;
            if is!(node, "th") {
                bg = 0xe8eff7;
            }
        } else if is!(node, "hr") {
            margins = [em * 2 / 3, 0, em * 2 / 3, 0];
            bg = style.color.unwrap_or(stroke);
        }
        border = style.border.map_or(border, |v| v * zoom).clamp(0, 8);
        if style.border.is_some() {
            stroke = font.fg;
        }
        stroke = style.border_color.unwrap_or(stroke);
        let radius = (style.radius.unwrap_or(0) * zoom).clamp(0, 127) as u8;
        let default_h = if is!(node, "hr") { zoom } else { 0 };
        let minimum = length(style.height, available, em, zoom, default_h);
        for i in 0..4 {
            margins[i] = length(style.margin[i], available, em, zoom, margins[i]);
            padding[i] = length(style.padding[i], available, em, zoom, padding[i]);
        }
        let hspace = (available - 1) / 2;
        margins[1] = margins[1].min(hspace);
        margins[3] = margins[3].min(hspace);
        let box_width = available - margins[1] - margins[3];
        let mut edges = padding.map(|v| v + border);
        edges[1] = edges[1].min((box_width - 1) / 2);
        edges[3] = edges[3].min((box_width - 1) / 2);
        let natural = box_width - edges[1] - edges[3];
        let max_width = length(style.max_width, available, em, zoom, natural);
        let inner = length(style.width, available, em, zoom, natural)
            .min(max_width)
            .clamp(1, natural);
        let outer = inner + edges[1] + edges[3];
        if style.margin[3] == Some(Length::Auto) {
            margins[3] = (box_width - outer)
                / if style.margin[1] == Some(Length::Auto) {
                    2
                } else {
                    1
                };
        }
        Self {
            margins,
            edges,
            outer,
            minimum,
            border,
            stroke,
            radius,
            background: style.background.unwrap_or(bg),
        }
    }
}

impl Page<'_> {
    // A name-only anchor or an invisible subtree should not consume the
    // finite set of keyboard link targets. Bound the lookahead like layout.
    fn link_content(&self, node: &Node, depth: usize, visible: bool) -> bool {
        if depth >= MAX_DEPTH || matches!(node.flow, Flow::Hidden | Flow::Base) {
            return false;
        }
        let visible = node.style.visible.unwrap_or(visible);
        if visible
            && (!node.text.trim().is_empty()
                || (is!(node, "img") && node.resource.is_some())
                || node.style.height.is_some())
        {
            return true;
        }
        node.children
            .iter()
            .any(|&child| self.link_content(&self.doc[child], depth + 1, visible))
    }

    fn field(&mut self, dst: &mut Block, id: TreeNode, font: Font, size: (i32, i32)) {
        if self.fields >= 64 {
            return;
        }
        let Some(mut payload) = forms::wire(self.doc, id, self.address, self.base) else {
            return;
        };
        let node = &self.doc[id];
        let s = &node.style;
        let hidden = size.0 == 0 || !font.text.visible || node.flow == Flow::Hidden;
        let (w, h) = if hidden {
            (0, 0)
        } else {
            let max = length(s.max_width, dst.width, font.size, self.zoom, dst.width);
            let w = length(s.width, dst.width, font.size, self.zoom, size.0);
            let def_h = if is!(node, "button") && (s.padding[0].is_some() || s.padding[2].is_some())
            {
                let padding = |i| length(s.padding[i], dst.width, font.size, self.zoom, 0);
                font.size + padding(0) + padding(2)
            } else {
                size.1
            };
            let h = length(s.height, dst.width, font.size, self.zoom, def_h);
            (w.min(max).clamp(1, dst.width), h.clamp(1, 4096))
        };
        let mut cmd = Command::inline(FIELD, font, w, h);
        cmd.id = self.fields;
        self.fields += 1;
        cmd.bg = s.background.unwrap_or(TRANSPARENT);
        cmd.radius = (s.radius.unwrap_or(0) * self.zoom).clamp(0, 127) as u8;
        if hidden {
            // Preserve document order even between two controls on one line.
            payload[1] |= 64;
            dst.line.push(Fragment {
                command: cmd,
                bytes: payload,
            });
        } else {
            dst.insert(self, cmd, &payload, h);
        }
    }

    fn image(&mut self, dst: &mut Block, node: &Node, font: Font) {
        if !font.text.visible {
            return;
        }
        let Some(index) = node.resource else {
            dst.text(self, &node.text, font);
            return;
        };
        let s = &node.style;
        let zoom = self.zoom;
        let intrinsic_w = if node.image_width > 0 {
            node.image_width
        } else {
            96
        };
        let intrinsic_h = if node.image_height > 0 {
            node.image_height
        } else {
            64
        };
        let mut w = length(s.width, dst.width, font.size, zoom, intrinsic_w * zoom);
        let mut h = length(s.height, dst.width, font.size, zoom, intrinsic_h * zoom);
        if w == 0 || h == 0 {
            return;
        }
        if s.width.is_some() && s.height.is_none() {
            h = (w * intrinsic_h / intrinsic_w).max(1);
        } else if s.height.is_some() && s.width.is_none() {
            w = (h * intrinsic_w / intrinsic_h).max(1);
        }
        let available = length(s.max_width, dst.width, font.size, zoom, dst.width).min(dst.width);
        if available == 0 {
            return;
        }
        if w > available {
            h = ((h as i64 * available as i64 / w as i64) as i32).max(1);
            w = available;
        }
        let mut cmd = Command::inline(IMAGE, font, w, h.clamp(1, 4096));
        cmd.id = index.into();
        cmd.radius = (s.radius.unwrap_or(0) * zoom).clamp(0, 127) as u8;
        let label: String = node
            .text
            .chars()
            .filter(|ch| !ch.is_control())
            .take(96)
            .collect();
        dst.insert(self, cmd, label.as_bytes(), cmd.h);
    }

    fn visit(
        &mut self,
        dst: &mut Block,
        id: TreeNode,
        parent: Font,
        depth: usize,
        force_block: bool,
    ) -> Option<usize> {
        if self.full || depth >= MAX_DEPTH || dst.y >= MAX_HEIGHT {
            return None;
        }
        let node = &self.doc[id];
        if matches!(node.kind, Kind::Text) {
            dst.text(self, &node.text, parent);
            return None;
        }
        if !matches!(node.kind, Kind::Element) || is!(node, "head", "title", "link", "meta") {
            return None;
        }
        if self.collapsed(id) {
            self.hidden_fields(dst, id, parent, depth);
            return None;
        }
        let block = force_block
            || matches!(node.flow, Flow::Block | Flow::Item | Flow::Cell)
            || (node.style.display != Some(Display::Inline)
                && is!(
                    node, "body", "html", "thead", "tfoot", "tbody", "center", "details", "caption"
                ));
        let mut font = parent.inherit(node, self.zoom, block);
        if node.action != 0 {
            font.action = node.action;
        } else if !node.onclick.is_empty() {
            font.action = id.address().addr().get() as u32;
        }
        if !node.href.is_empty()
            && self.links < 128
            && self.link_content(node, depth, font.text.visible)
            && let Some(url) = vibe_url::resolve(self.base, &node.href)
            && unsafe { lady_link(url.as_ptr(), url.len()) }
        {
            self.links += 1;
            font.link = self.links;
            self.push(
                Command {
                    kind: LINK,
                    link: font.link,
                    ..Command::default()
                },
                url.as_bytes(),
            );
        }
        if is!(node, "br") {
            dst.flush(self, font.line_height(self.zoom));
            self.newline = true;
            return None;
        }
        let field = forms::dimensions(self.doc, id, font.size);
        if field.is_some() || is!(node, "img") {
            if block {
                dst.flush(self, 0);
            }
            if let Some(dimensions) = field {
                self.field(dst, id, font, dimensions);
            } else {
                self.image(dst, node, font);
            }
            if block {
                dst.flush(self, 0);
                self.newline = true;
            }
            return None;
        }
        if !block {
            self.children(dst, node, font, depth);
            return None;
        }
        dst.flush(self, 0);
        self.newline = true;
        let model = BoxModel::for_node(node, dst.width, font, self.zoom);
        let [top, right, bottom, left] = model.edges;
        let x = dst.x + model.margins[3];
        let y = (dst.y + model.margins[0].max(dst.margin)).min(MAX_HEIGHT);
        let mut inner = Block::new(
            x + left,
            (y + top).min(MAX_HEIGHT),
            model.outer - left - right,
            font.align,
        );
        let paint = font.text.visible
            && (model.background != TRANSPARENT
                || model.border > 0
                || font.link != 0
                || font.action != 0);
        let background = if paint {
            self.push(
                Command {
                    kind: RECT,
                    x,
                    y,
                    w: model.outer,
                    fg: model.stroke,
                    bg: model.background,
                    id: model.border as u16,
                    radius: model.radius,
                    link: font.link,
                    action: font.action,
                    ..Command::default()
                },
                &[],
            )
        } else {
            None
        };
        if node.flow == Flow::Item && font.text.visible {
            dst.number += 1;
            let ordered = node.parent.is_some_and(|p| is!(self.doc[p], "ol"));
            let marker = if ordered {
                format!("{}.", dst.number)
            } else {
                "•".to_owned()
            };
            let width = marker.chars().map(|c| font.advance(c)).sum();
            let mut cmd = Command::inline(TEXT, font, width, font.size);
            cmd.x = (inner.x - width - font.size / 2).max(0);
            cmd.y = inner.y + (font.line_height(self.zoom) - font.size) / 2;
            self.push(cmd, marker.as_bytes());
            inner.space = font.advance(' ');
        }
        self.children(&mut inner, node, font, depth);
        inner.flush(self, 0);
        let content = (inner.y + inner.margin - y - top).max(model.minimum);
        let height = top + content + bottom;
        if let Some(offset) = background {
            self.set_height(offset, height);
        }
        dst.y = (y + height).min(MAX_HEIGHT);
        dst.margin = model.margins[2];
        self.newline = true;
        background
    }

    fn children(&mut self, dst: &mut Block, node: &Node, font: Font, depth: usize) {
        let row =
            is!(node, "tr") || (node.style.flex == Some(true) && node.style.column != Some(true));
        if row && self.row(dst, node, font, depth) {
            return;
        }
        let mut gap = 0;
        if node.style.flex == Some(true) {
            gap = length(node.style.gap, dst.width, font.size, self.zoom, 0);
        }
        let mut first = true;
        for &child in &node.children {
            if self.full {
                break;
            }
            let item = &self.doc[child];
            let stacked = node.style.flex == Some(true)
                && matches!(item.kind, Kind::Element)
                && !self.collapsed(child);
            if stacked {
                if !first {
                    dst.margin = dst.margin.max(gap);
                }
                first = false;
            }
            self.visit(dst, child, font, depth + 1, stacked);
        }
    }

    // Table rows and simple horizontal flex containers share a lane
    // allocator. Narrow flex rows stack, avoiding unusably small columns.
    fn row(&mut self, dst: &mut Block, node: &Node, font: Font, depth: usize) -> bool {
        let table = is!(node, "tr");
        let is_cell = |child: &Node| {
            matches!(child.kind, Kind::Element)
                || (matches!(child.kind, Kind::Text) && !child.text.trim().is_empty())
        };
        let count = node
            .children
            .iter()
            .copied()
            .filter(|&id| !self.collapsed(id) && is_cell(&self.doc[id]))
            .take(33)
            .count() as i32;
        if count == 0 || count > 32 {
            return false;
        }
        let gap = length(node.style.gap, dst.width, font.size, self.zoom, 0).min(4096);
        let usable = dst.width - gap * (count - 1);
        if usable < count * (if table { 24 } else { 96 * self.zoom }) {
            return false;
        }
        dst.flush(self, 0);
        let y = dst.y + dst.margin;
        let mut end = y;
        let mut backgrounds = Vec::new();
        let mut i = 0;
        for &id in &node.children {
            if self.full {
                break;
            }
            if self.collapsed(id) {
                self.hidden_fields(dst, id, font, depth + 1);
                dst.flush(self, 0);
                continue;
            }
            if !is_cell(&self.doc[id]) {
                continue;
            }
            let start = usable * i / count;
            let w = usable * (i + 1) / count - start;
            let mut lane = Block::new(dst.x + start + i * gap, y, w, font.align);
            i += 1;
            let bg = self.visit(&mut lane, id, font, depth + 1, true);
            lane.flush(self, 0);
            if let Some(pos) = bg {
                let child = &self.doc[id];
                if child.style.height.is_none()
                    && child.style.margin[0].is_none()
                    && child.style.margin[2].is_none()
                    && matches!(child.flow, Flow::Block | Flow::Cell)
                {
                    backgrounds.push(pos);
                }
            }
            end = end.max(lane.y + lane.margin);
        }
        for pos in backgrounds {
            self.set_height(pos, end - y);
        }
        dst.y = end.min(MAX_HEIGHT);
        dst.margin = 0;
        true
    }
}

pub(super) fn render(
    doc: &Document,
    address: &str,
    width: i32,
    zoom: i32,
    limit: usize,
) -> Option<Vec<u8>> {
    if limit < HEADER || !(1..=2).contains(&zoom) || !(1..=1920).contains(&width) {
        return None;
    }
    let base = doc
        .base
        .and_then(|id| vibe_url::resolve(address, &doc[id].href));
    let mut page = Page {
        doc,
        address,
        base: base.as_deref().unwrap_or(address),
        zoom,
        data: Vec::new(),
        limit,
        count: 0,
        fields: 0,
        links: 0,
        full: false,
        text_bytes: 0,
        newline: false,
    };
    let mut root = Block::new(0, 0, width, Align::Left);
    let font = Font::initial(zoom);
    // HTML propagates a body's background to the canvas if the root has no
    // background. Use a tall clipped rect so even short pages fill the view.
    let html = doc.nodes.iter().find(|node| is!(node, "html"));
    let body = doc.nodes.iter().find(|node| is!(node, "body"));
    let bg = [html, body]
        .into_iter()
        .flatten()
        .filter_map(|n| n.style.background)
        .find(|&color| color != TRANSPARENT)
        .unwrap_or(0xffffff);
    page.push(
        Command {
            kind: RECT,
            w: width,
            h: MAX_HEIGHT,
            bg,
            fg: TRANSPARENT,
            ..Command::default()
        },
        &[],
    );
    for &id in &doc[handle(0)].children {
        page.visit(&mut root, id, font, 0, false);
    }
    root.flush(&mut page, 0);
    let h = (root.y + root.margin).clamp(1, MAX_HEIGHT);
    page.push(
        Command {
            kind: END,
            h,
            ..Command::default()
        },
        &[],
    );
    Some(page.data)
}
