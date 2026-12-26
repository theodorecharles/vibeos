//! VibeOS TreeHost. LibWeb drives all insertions, including implied elements,
//! foster parenting and reparenting; this adapter only retains what we can draw.

use crate::parser::*;
use crate::prelude::*;
use crate::style::{Case, Display, Element, Sheet, Style, TextStyle};
use crate::{Utf16View, tokenizer::HtmlTokenizer};
use core::ptr::NonNull;

#[path = "forms.rs"]
mod forms;
#[path = "resources.rs"]
mod resources;
#[path = "scripting.rs"]
mod scripting;
#[path = "layout.rs"]
mod layout;

unsafe extern "C" {
    fn lady_link(bytes: *const u8, len: usize) -> bool;
}

#[derive(Clone, Copy)]
enum Kind {
    Document,
    Other,
    Element,
    Text,
}

#[derive(Clone, Copy, PartialEq)]
enum Flow {
    Inline,
    Hidden,
    Block,
    Base,
    Item,
    Cell,
}

struct Node {
    parent: Option<TreeNode>,
    children: Vec<TreeNode>,
    template: Option<TreeNode>,
    kind: Kind,
    flow: Flow,
    heading: bool,
    style: Style,
    element: Element,
    text: String,
    href: String,
    src: String,
    rel: String,
    external: String,
    resource: Option<u8>,
    image_width: i32,
    image_height: i32,
    script_type: String,
    script_src: String,
    onclick: String,
    action: u32,
    form: Option<Box<forms::Field>>,
}

impl Node {
    fn new(kind: Kind) -> Self {
        Self {
            parent: None,
            children: Vec::new(),
            template: None,
            kind,
            flow: Flow::Inline,
            heading: false,
            style: Style::default(),
            element: Element::default(),
            text: String::new(),
            href: String::new(),
            src: String::new(),
            rel: String::new(),
            external: String::new(),
            resource: None,
            image_width: 0,
            image_height: 0,
            script_type: String::new(),
            script_src: String::new(),
            onclick: String::new(),
            action: 0,
            form: None,
        }
    }

    fn element(element: ElementForToken<'_>) -> Self {
        let mut node = Self::new(Kind::Element);
        let tag = element.local_name;
        node.form = forms::Field::parse(&element);
        node.element.tag = crate::token::TagId::for_name(&string(Utf16View::Utf16(&tag.to_utf16())));
        node.heading = ["h1", "h2", "h3", "h4", "h5", "h6"]
            .iter()
            .any(|name| tag.equals(name));
        node.flow = if ["script", "style", "template", "iframe", "noembed", "noframes"]
            .iter()
            .any(|name| tag.equals(name))
        {
            Flow::Hidden
        } else if [
            "div",
            "address",
            "article",
            "aside",
            "blockquote",
            "br",
            "dd",
            "dl",
            "dt",
            "fieldset",
            "figcaption",
            "figure",
            "footer",
            "form",
            "h1",
            "h2",
            "h3",
            "h4",
            "h5",
            "h6",
            "header",
            "hr",
            "main",
            "nav",
            "ol",
            "p",
            "section",
            "summary",
            "table",
            "title",
            "tr",
            "ul",
        ]
        .iter()
        .any(|name| tag.equals(name))
        {
            Flow::Block
        } else if tag.equals("base") {
            Flow::Base
        } else if tag.equals("li") {
            Flow::Item
        } else if tag.equals("pre") || tag.equals("textarea") {
            Flow::Block
        } else if tag.equals("td") || tag.equals("th") {
            Flow::Cell
        } else {
            Flow::Inline
        };
        for attr in element.attributes {
            if attr.local_name.equals("hidden") {
                node.flow = Flow::Hidden;
            }
            if (tag.equals("a") || tag.equals("base") || tag.equals("link")) && attr.local_name.equals("href") {
                let value = string(attr.value);
                let url = value.trim();
                if url.len() < 512 && !value.chars().any(char::is_control) {
                    node.href.push_str(url);
                }
            }
            if attr.local_name.equals("onclick") {
                node.onclick = string(attr.value);
            }
            if tag.equals("link") && attr.local_name.equals("rel") {
                node.rel = string(attr.value);
            }
            if tag.equals("script") {
                if attr.local_name.equals("src") {
                    node.script_src = string(attr.value);
                } else if attr.local_name.equals("type") {
                    node.script_type = string(attr.value);
                }
            }
            if tag.equals("img") {
                if attr.local_name.equals("src") {
                    node.src = string(attr.value);
                }
                if attr.local_name.equals("width") || attr.local_name.equals("height") {
                    let px = string(attr.value).trim().parse::<i32>().unwrap_or(0).clamp(0,8192);
                    if attr.local_name.equals("width") { node.image_width = px; }
                    else { node.image_height = px; }
                }
            }
            if attr.local_name.equals("style") {
                node.style = Style::parse(attr.value);
            }
            if attr.local_name.equals("id") {
                node.element.id = string(attr.value).into_boxed_str();
            }
            if attr.local_name.equals("class") {
                node.element.classes = string(attr.value).into_boxed_str();
            }
            if tag.equals("img") && attr.local_name.equals("alt") {
                node.text = string(attr.value);
            }
        }
        node
    }
}

fn string(text: Utf16View<'_>) -> String {
    char::decode_utf16(text.code_units())
        .map(|c| c.unwrap_or(char::REPLACEMENT_CHARACTER))
        .collect()
}

// Handles are nonzero, one-based indices, never dereferenced as pointers.
// Reallocating the vector leaves all of LibWeb's existing handles valid.
fn handle(index: usize) -> TreeNode {
    let tag = NonNull::new(core::ptr::without_provenance_mut(index + 1)).unwrap();
    unsafe { TreeNode::from_address(tag) }
}

struct Document {
    nodes: Vec<Node>,
    base: Option<TreeNode>,
}

impl core::ops::Index<TreeNode> for Document {
    type Output = Node;
    fn index(&self, node: TreeNode) -> &Node {
        &self.nodes[node.address().addr().get() - 1]
    }
}

impl core::ops::IndexMut<TreeNode> for Document {
    fn index_mut(&mut self, node: TreeNode) -> &mut Node {
        &mut self.nodes[node.address().addr().get() - 1]
    }
}

impl Document {
    fn create(&mut self, node: Node) -> TreeNode {
        let id = handle(self.nodes.len());
        self.nodes.push(node);
        id
    }

    fn position(&self, child: TreeNode) -> usize {
        let parent = self[child].parent.unwrap();
        self[parent].children.iter().position(|n| *n == child).unwrap()
    }

    fn remove(&mut self, child: TreeNode) {
        if let Some(parent) = self[child].parent {
            let index = self.position(child);
            self[parent].children.remove(index);
            self[child].parent = None;
        }
    }

    fn cannot_insert(&self, parent: TreeNode, child: TreeNode) -> bool {
        let mut ancestor = Some(parent);
        while let Some(current) = ancestor {
            if current == child {
                return true;
            }
            ancestor = self[current].parent;
        }
        matches!(self[parent].kind, Kind::Document)
            && matches!(self[child].kind, Kind::Element)
            && self[parent]
                .children
                .iter()
                .any(|n| matches!(self[*n].kind, Kind::Element))
    }

    fn insert(&mut self, parent: TreeNode, child: TreeNode, offset: usize) {
        let reference = self[parent].children.get(offset).copied();
        if reference == Some(child) {
            return;
        }
        self.remove(child);
        if self.cannot_insert(parent, child) {
            return;
        }
        let index = reference
            .map(|id| self.position(id))
            .unwrap_or(self[parent].children.len());
        self[parent].children.insert(index, child);
        self[child].parent = Some(parent);
    }

    fn text(&mut self, at: AdjustedInsertionLocation, text: TreeText<'_>) {
        let parent = at.parent;
        if matches!(self[parent].kind, Kind::Document) {
            return;
        }
        let i = at.offset.min(self[parent].children.len());
        let dest = if i > 0 && matches!(self[self[parent].children[i - 1]].kind, Kind::Text) {
            self[parent].children[i - 1]
        } else {
            let id = self.create(Node::new(Kind::Text));
            self.insert(parent, id, i);
            id
        };
        self[dest].text.extend(
            char::decode_utf16(text.text().code_units()).map(|c| c.unwrap_or(char::REPLACEMENT_CHARACTER)),
        );
    }

    fn parse(input: &str) -> Self {
        let mut document = Document {
            nodes: vec![Node::new(Kind::Document)],
            base: None,
        };
        let mut tree = TreeConstruction::default();
        let units: Vec<u16> = input.encode_utf16().collect();
        let mut tokenizer = HtmlTokenizer::new(Utf16View::Utf16(&units));
        let context = NonNull::from_mut(&mut document).cast();
        loop {
            // SAFETY: Document, tokenizer and parser are live throughout.
            // Only TreeHost callbacks access the document during each run.
            let result = unsafe {
                TreeConstruction::run(
                    &raw mut tree,
                    &HOST,
                    &raw mut tokenizer,
                    HostParser::new(context),
                    false,
                    false,
                    false,
                )
            };
            match result {
                RunResult::Ok => break,
                RunResult::ExecuteScript => {
                    tree.take_pending_script();
                }
                RunResult::ExecuteSvgScript => {
                    tree.take_pending_svg_script();
                }
                RunResult::ProcessMetaElement => {
                    tree.take_pending_meta_element();
                }
            }
        }
        unsafe {
            TreeConstruction::pop_all_open_elements(&raw mut tree, &HOST, HostParser::new(context));
        }
        document
    }

    fn apply_styles(&mut self, viewport_width: i32) {
        use crate::token::TagId;
        let mut sheet = Sheet::default();
        sheet.set_viewport(viewport_width);
        // Skip template contents and other nodes detached from the document.
        let mut pending = vec![handle(0)];
        let mut base = None;
        while let Some(id) = pending.pop() {
            let node = &self[id];
            if node.flow == Flow::Base && base.is_none() && !node.href.is_empty() {
                base = Some(id);
            }
            if node.element.tag == TagId::for_name("link") && !node.external.is_empty() {
                sheet.extend(&node.external);
            }
            if node.element.tag == TagId::for_name("style") {
                for child in &node.children {
                    sheet.extend(&self[*child].text);
                }
            }
            pending.extend(node.children.iter().rev());
        }
        self.base = base;
        sheet.order();
        for i in 0..self.nodes.len() {
            let node = &self.nodes[i];
            if !matches!(node.kind, Kind::Element) || matches!(node.flow, Flow::Hidden | Flow::Base) {
                continue;
            }
            let computed = sheet.cascade_with(&node.element, node.style, || {
                core::iter::successors(node.parent, |&parent| self[parent].parent)
                    .take(64)
                    .map(|parent| &self[parent].element)
            });
            let node = &mut self.nodes[i];
            node.style = computed;
            if node.element.tag == TagId::for_name("pre") || node.element.tag == TagId::for_name("textarea") {
                node.style.pre.get_or_insert(true);
            }
            node.flow = match node.style.display {
                Some(Display::Hidden) => Flow::Hidden,
                Some(Display::Inline) => Flow::Inline,
                Some(Display::Block) => Flow::Block,
                None => node.flow,
            }
        }
    }

    fn render(&self, address: &str, limit: usize) -> Option<String> {
        let mut output = String::new();
        let mut remaining_links = if address.is_empty() { 0 } else { 128 };
        let base = self
            .base
            .and_then(|id| vibe_url::resolve(address, &self[id].href));
        let base = base.as_deref().unwrap_or(address);
        let mut space = false;
        let mut line_start = true;
        let mut link = None;
        let mut heading = None;
        let mut stack = vec![(handle(0), false, TextStyle::INITIAL)];
        while let Some((id, closing, parent)) = stack.pop() {
            let node = &self[id];
            let block = matches!(node.flow, Flow::Block | Flow::Item);
            if matches!(node.flow, Flow::Hidden | Flow::Base) {
                continue;
            }
            if closing {
                if link == Some(id) {
                    output.push('\x03');
                    link = None;
                }
                if heading == Some(id) {
                    output.push('\x05');
                    heading = None;
                }
            }
            if block && !line_start {
                output.push('\n');
                line_start = true;
                space = false;
            }
            if !closing {
                let style = parent.inherit(node.style);
                if style.visible {
                    if node.heading && heading.is_none() && !address.is_empty() {
                        output.push('\x04');
                        heading = Some(id);
                    }
                    if node.flow == Flow::Item {
                        output.push_str("* ");
                        line_start = false;
                    } else if node.flow == Flow::Cell {
                        space = !line_start;
                    }
                    if remaining_links > 0
                        && node.element.tag == crate::token::TagId::for_name("a")
                        && !node.href.is_empty()
                        && link.is_none()
                        && let Some(target) = vibe_url::resolve(base, &node.href)
                        && unsafe { lady_link(target.as_ptr(), target.len()) }
                    {
                        remaining_links -= 1;
                        if space {
                            output.push(' ');
                            space = false;
                        }
                        output.push('\x01');
                        output.push_str(&target);
                        output.push('\x02');
                        link = Some(id);
                    }
                    for ch in node.text.chars() {
                        if matches!(ch, ' ' | '\r' | '\t' | '\n' | '\x0c') {
                            if style.pre {
                                output.push(if ch == '\n' { '\n' } else { ' ' });
                                line_start = ch == '\n';
                            } else {
                                space = !line_start;
                            }
                        } else if !ch.is_control() {
                            if space {
                                output.push(' ');
                                space = false;
                            }
                            match style.case {
                                Case::Normal => output.push(ch),
                                Case::Upper => output.extend(ch.to_uppercase()),
                                Case::Lower => output.extend(ch.to_lowercase()),
                            }
                            line_start = false;
                        }
                    }
                }
                stack.push((id, true, style));
                stack.extend(node.children.iter().rev().map(|&child| (child, false, style)));
            }
            if output.len() > limit {
                return None;
            }
        }
        if !line_start {
            output.push('\n');
        }
        (output.len() <= limit).then_some(output)
    }
}

// SAFETY: The only HostParser instances passed to HOST are constructed
// above for a live Document. No callback invokes scripts or reenters.
fn doc<'a>(host: &'a HostParser<'_>) -> &'a Document {
    unsafe { host.context().cast::<Document>().as_ref() }
}
fn dom<'a>(host: &'a mut HostParser<'_>) -> &'a mut Document {
    unsafe { host.context().cast::<Document>().as_mut() }
}

static HOST: TreeHost = TreeHost {
    document_node: |_| handle(0),
    document_html_element: |h| {
        doc(h)[handle(0)]
            .children
            .iter()
            .copied()
            .find(|id| matches!(doc(h)[*id].kind, Kind::Element))
    },
    set_document_quirks_mode: |_, _| {},
    document_is_iframe_srcdoc_document: |_| false,
    log_parse_error: |_| {},
    parse_errors_enabled: || false,
    create_document_type: |h, _, _, _| dom(h).create(Node::new(Kind::Other)),
    create_comment: |h, _| dom(h).create(Node::new(Kind::Other)),
    insert_text: |h, at, text| dom(h).text(at, text),
    add_missing_attribute: |h, id, name, _| {
        if name.equals("hidden") {
            dom(h)[id].flow = Flow::Hidden
        }
    },
    remove_node: |h, node| dom(h).remove(node),
    handle_element_popped: |_, _| {},
    set_script_source_line: |_, _, _| {},
    mark_script_already_started: |_, _| {},
    parent_node: |h, node| doc(h)[node].parent,
    element_cannot_be_inserted: |h, parent, node| {
        doc(h)[node].parent.is_some() || doc(h).cannot_insert(parent, node)
    },
    node_index: |h, node| doc(h).position(node),
    create_element: |h, element| dom(h).create(Node::element(element)),
    append_child: |h, parent, child| dom(h).insert(parent, child, APPEND_CHILD_OFFSET),
    insert_node: |h, at, child, _| dom(h).insert(at.parent, child, at.offset),
    reinsert_last_node: |h, at, child| dom(h).insert(at.parent, child, at.offset),
    move_all_children: |h, from, to| {
        let doc = dom(h);
        for child in core::mem::take(&mut doc[from].children) {
            doc[child].parent = None;
            doc.insert(to, child, APPEND_CHILD_OFFSET);
        }
    },
    template_content: |h, id| {
        let doc = dom(h);
        if let Some(content) = doc[id].template {
            return content;
        }
        let content = doc.create(Node::new(Kind::Other));
        doc[id].template = Some(content);
        content
    },
    attach_declarative_shadow_root: |_, _| None,
    set_template_content: |h, id, content| dom(h)[id].template = Some(content),
    is_shadow_host: |_, _| false,
    sanitizer_action: |_, _| SanitizerAction::Keep,
    child_at_index: |h, node, i| doc(h)[node].children.get(i).copied(),
    declarative_shadow_root_attributes: |_, _| 0,
    set_script_text_from_parser: |_, _| {},
};

/// The C++ caller owns both non-overlapping buffers for the entire call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn lady_render(
    input: *const u8,
    len: usize,
    output: *mut u8,
    limit: usize,
    base: *const u8,
    base_len: usize,
) -> isize {
    let address = unsafe { core::slice::from_raw_parts(base, base_len) };
    let Ok(address) = core::str::from_utf8(address) else {
        return -1;
    };
    let bytes = unsafe { core::slice::from_raw_parts(input, len) };
    let input = String::from_utf8_lossy(bytes);
    let mut document = Document::parse(input.strip_prefix('\u{feff}').unwrap_or(&input));
    // Plain-text extraction has no screen viewport.
    document.apply_styles(0);
    let Some(body) = document.render(address, limit) else {
        return -1;
    };
    unsafe { body.as_ptr().copy_to_nonoverlapping(output, body.len()) };
    body.len() as isize
}

/// Layout entry point for the isolated browser process. The CLI keeps the
/// plain-text path and never executes script from a local file. Only the
/// browser supplies the viewport and previously dispatched event handles.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn lady_page(
    input: *const u8, len: usize, output: *mut u8, limit: usize,
    base: *const u8, base_len: usize, view: *const u32, words: usize,
) -> isize {
    if !(2..=66).contains(&words) || limit < 256 { return -1; }
    let settings = unsafe { core::slice::from_raw_parts(view, words) };
    let width = settings[0].clamp(160, 1920) as i32;
    let zoom = settings[1].clamp(1, 2) as i32;
    let Ok(address) = core::str::from_utf8(unsafe { core::slice::from_raw_parts(base, base_len) }) else {
        return -1;
    };
    let source = String::from_utf8_lossy(unsafe { core::slice::from_raw_parts(input, len) });
    let mut doc = Document::parse(source.strip_prefix('\u{feff}').unwrap_or(&source));
    let mut metadata = Vec::new();
    resources::load(&mut doc, address, &mut metadata);
    scripting::run(&mut doc, &settings[2..]);
    doc.apply_styles(width / zoom);

    let mut title = String::new();
    if let Some(element) = doc.nodes.iter().find(|n| n.element.tag == crate::token::TagId::for_name("title")) {
        for &child in &element.children {
            for c in doc[child].text.chars().filter(|c| !c.is_control()) {
                if title.len() + c.len_utf8() > 99 { break; }
                title.push(c);
            }
        }
    }
    // Header signature, title byte length, title, then typed display records.
    let header = 8 + title.len() + metadata.len();
    if header > limit { return -1; }
    let Some(body) = layout::render(&doc, address, width, zoom, limit - header) else {
        return -1;
    };
    if body.len() > limit - header { return -1; }
    let out = unsafe { core::slice::from_raw_parts_mut(output, header + body.len()) };
    out[..4].copy_from_slice(b"VBL1");
    out[4..8].copy_from_slice(&(title.len() as u32).to_le_bytes());
    out[8..8+title.len()].copy_from_slice(title.as_bytes());
    out[8+title.len()..header].copy_from_slice(&metadata);
    out[header..].copy_from_slice(&body);
    out.len() as isize
}
