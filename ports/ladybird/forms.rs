//! Interactive controls from LibWeb's DOM, serialized for the VibeOS view.
//! URL parsing and form ownership happen here. The kernel retains editable
//! state and will only send it after an explicit click or key press.
use super::*;

#[derive(Clone, Copy, Eq, PartialEq)]
#[repr(u8)]
enum Control {
    Text = 1,
    Password,
    Check,
    Radio,
    Hidden,
    Submit,
    Reset,
    Button,
    Area,
    Select,
    Unavailable,
    // The remaining descriptors do not get display records.
    Owner,
    Option,
    Group,
}

pub(super) struct Field {
    kind: Control,
    pub(super) value: String,
    pub(super) checked: bool,
    name: String,
    hint: String,
    owner: Option<TreeNode>,
    owner_id: Option<String>,
    action: Option<String>,
    method: Option<String>,
    disabled: bool,
    readonly: bool,
    required: bool,
    has_value: bool,
    unsupported: bool,
    limit: u16,
    cols: i32,
    rows: i32,
}

impl Field {
    pub(super) fn parse(el: &ElementForToken<'_>) -> Option<Box<Self>> {
        let tag = el.local_name;
        let kind = if tag.equals("input") {
            Control::Text
        } else if tag.equals("textarea") {
            Control::Area
        } else if tag.equals("button") {
            Control::Submit
        } else if tag.equals("select") {
            Control::Select
        } else if tag.equals("option") {
            Control::Option
        } else if tag.equals("form") {
            Control::Owner
        } else if tag.equals("fieldset") || tag.equals("optgroup") {
            Control::Group
        } else {
            return None;
        };
        let mut field = Self {
            kind,
            value: String::new(),
            checked: false,
            name: String::new(),
            hint: String::new(),
            owner: el.form_element,
            owner_id: None,
            action: None,
            method: None,
            disabled: false,
            readonly: false,
            required: false,
            has_value: false,
            unsupported: false,
            limit: 511,
            cols: 20,
            rows: 2,
        };
        for attr in el.attributes {
            let is = |s| attr.local_name.equals(s);
            let value = || string(attr.value);
            if is("type") && (tag.equals("input") || tag.equals("button")) {
                field.kind = match value().to_ascii_lowercase().as_str() {
                    "button" => Control::Button,
                    "reset" => Control::Reset,
                    "submit" => Control::Submit,
                    _ if tag.equals("button") => Control::Submit,
                    "hidden" => Control::Hidden,
                    "checkbox" => Control::Check,
                    "radio" => Control::Radio,
                    "password" => Control::Password,
                    "file" | "image" | "range" | "color" => Control::Unavailable,
                    _ => Control::Text,
                };
            } else if is("name") {
                field.name = value();
            } else if is("value") {
                field.has_value = true;
                field.value = value();
            } else if is("placeholder") {
                field.hint = value();
            } else if is("checked") || (kind == Control::Option && is("selected")) {
                field.checked = true;
            } else if is("disabled") {
                field.disabled = true;
            } else if is("readonly") {
                field.readonly = true;
            } else if is("required") {
                field.required = true;
            } else if is("form") {
                field.owner_id = Some(value());
            } else if is(if kind == Control::Owner {
                "action"
            } else {
                "formaction"
            }) {
                field.action = Some(value());
            } else if is(if kind == Control::Owner {
                "method"
            } else {
                "formmethod"
            }) {
                field.method = Some(value().to_ascii_lowercase());
            } else if is(if kind == Control::Owner {
                "enctype"
            } else {
                "formenctype"
            }) {
                if !value().eq_ignore_ascii_case("application/x-www-form-urlencoded") {
                    field.unsupported = true;
                }
            } else if kind == Control::Select && is("multiple") {
                field.unsupported = true;
            } else if is("maxlength") {
                if let Ok(n) = value().parse::<u16>() {
                    field.limit = n.min(511);
                }
            } else if is("size") || is("cols") {
                field.cols = value().parse::<i32>().unwrap_or(20).clamp(1, 80);
            } else if is("rows") {
                field.rows = value().parse::<i32>().unwrap_or(2).clamp(1, 8);
            }
        }
        if matches!(field.kind, Control::Check | Control::Radio) && !field.has_value {
            field.value = "on".into();
        }
        Some(Box::new(field))
    }

    fn parent(&self, doc: &Document, id: TreeNode) -> Option<TreeNode> {
        if let Some(name) = &self.owner_id {
            if name.is_empty() {
                return None;
            }
            let index = doc.nodes.iter().position(|n| &*n.element.id == name)?;
            return Some(handle(index));
        }
        self.owner.or_else(|| {
            core::iter::successors(doc[id].parent, |&p| doc[p].parent).find(|&p| {
                doc[p]
                    .form
                    .as_ref()
                    .is_some_and(|f| f.kind == Control::Owner)
            })
        })
    }

    fn label(&self, doc: &Document, id: TreeNode) -> String {
        let label = if doc[id].element.tag == crate::token::TagId::for_name("button") {
            content(doc, id)
        } else {
            self.value.clone()
        };
        if !label.trim().is_empty() {
            label.split_ascii_whitespace().collect::<Vec<_>>().join(" ")
        } else {
            match self.kind {
                Control::Submit => "Submit",
                Control::Reset => "Reset",
                _ => "Button",
            }
            .into()
        }
    }
}

fn content(doc: &Document, id: TreeNode) -> String {
    let mut result = String::new();
    let mut pending = vec![id];
    while let Some(n) = pending.pop() {
        if matches!(doc[n].flow, Flow::Hidden) {
            continue;
        }
        result.push_str(&doc[n].text);
        pending.extend(doc[n].children.iter().rev());
    }
    result
}

pub(super) fn dimensions(doc: &Document, id: TreeNode, font_px: i32) -> Option<(i32, i32)> {
    let f = doc[id].form.as_ref()?;
    let em = font_px.clamp(8, 96);
    let unit = (em * 3 + 2) / 5;
    let h = em + (em * 3 / 4).max(8);
    match f.kind {
        Control::Owner | Control::Group | Control::Option => None,
        Control::Hidden => Some((0, 0)),
        Control::Check | Control::Radio => Some((em + 3, em + 3)),
        Control::Button | Control::Reset | Control::Submit => {
            let n = f.label(doc, id).chars().take(60).count() as i32;
            Some(((unit * n + em * 2).max(4 * em), h))
        }
        Control::Area => Some((unit * f.cols + em, em * 4 / 3 * f.rows + em / 2)),
        Control::Select => Some((unit * 17 + em, h)),
        _ => Some((unit * f.cols + em, h)),
    }
}

fn disabled(doc: &Document, id: TreeNode) -> bool {
    core::iter::successors(Some(id), |&p| doc[p].parent)
        .any(|p| doc[p].form.as_ref().is_some_and(|f| f.disabled))
}

// Cap the representation even if a document supplies pathological attributes.
// Oversize names and values make a form non-submittable rather than silently
// changing the request. A visible label, on the other hand, can be elided.
fn string_field(bytes: &mut Vec<u8>, text: &str, max: usize, strict: bool) {
    let mut end = text.len().min(max);
    while !text.is_char_boundary(end) {
        end -= 1;
    }
    if strict && (end != text.len() || text.as_bytes().contains(&0)) {
        bytes[1] |= 32;
    }
    bytes.extend(text.as_bytes()[..end].iter().copied().filter(|&b| b != 0));
    bytes.push(0);
}

pub(super) fn wire(doc: &Document, id: TreeNode, address: &str, base: &str) -> Option<Vec<u8>> {
    let f = doc[id].form.as_ref()?;
    if matches!(f.kind, Control::Owner | Control::Group | Control::Option) {
        return None;
    }
    let mut bytes = vec![f.kind as u8, 0];
    let mut action = None;
    let mut owner = 0u32;
    if let Some(parent) = f.parent(doc, id)
        && let Some(form) = &doc[parent].form
        && form.kind == Control::Owner
    {
        owner = parent.address().addr().get() as u32;
        let target = f
            .action
            .as_ref()
            .or(form.action.as_ref())
            .map_or("", |s| s.trim());
        action = if target.is_empty() {
            vibe_url::resolve(address, address)
        } else {
            vibe_url::resolve(base, target)
        }
        .filter(|url| unsafe { lady_link(url.as_ptr(), url.len()) });
        match f
            .method
            .as_ref()
            .or(form.method.as_ref())
            .map(String::as_str)
        {
            Some("post") => {
                bytes[1] |= 16;
                if form.unsupported {
                    bytes[1] |= 32;
                }
            }
            Some("get" | "") | None => {}
            _ => bytes[1] |= 32,
        }
    }
    if disabled(doc, id) {
        bytes[1] |= 1;
    }
    if f.checked {
        bytes[1] |= 2;
    }
    if f.required {
        bytes[1] |= 4;
    }
    if f.readonly {
        bytes[1] |= 8;
    }
    if f.unsupported || f.kind == Control::Unavailable {
        bytes[1] |= 32;
    }
    bytes.extend_from_slice(&f.limit.to_le_bytes());
    bytes.extend_from_slice(&owner.to_le_bytes());
    let mut value = f.value.clone();
    let mut label = f.hint.clone();
    match f.kind {
        Control::Area if !f.has_value && value.is_empty() => value = content(doc, id),
        Control::Button | Control::Submit | Control::Reset => label = f.label(doc, id),
        Control::Unavailable => label = "Unsupported control".into(),
        _ => {}
    }
    string_field(&mut bytes, &f.name, 95, true);
    string_field(&mut bytes, &value, 511, true);
    string_field(&mut bytes, &label, 111, false);
    string_field(&mut bytes, action.as_deref().unwrap_or(""), 511, true);

    if f.kind == Control::Select {
        let count = bytes.len();
        bytes.extend_from_slice(&[0, 0]);
        let mut children = vec![id];
        while let Some(child) = children.pop() {
            if let Some(o) = &doc[child].form
                && o.kind == Control::Option
            {
                if disabled(doc, child) {
                    continue;
                }
                if bytes[count] == 24 {
                    bytes[1] |= 32;
                    break;
                }
                if o.checked {
                    bytes[count + 1] = bytes[count];
                }
                bytes[count] += 1;
                let option_label = content(doc, child);
                let option_label = option_label.trim();
                let option_value = if o.has_value {
                    o.value.as_str()
                } else {
                    option_label
                };
                string_field(&mut bytes, option_value, 95, true);
                string_field(&mut bytes, option_label, 95, false);
            } else {
                children.extend(doc[child].children.iter().rev());
            }
        }
        if bytes[count] == 0 {
            bytes[1] |= 1;
        }
    }
    Some(bytes)
}
