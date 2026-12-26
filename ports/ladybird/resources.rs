//! Discover external assets by traversing the connected LibWeb tree.
//! The first layout requests URLs. A second pass reads the immutable
//! responses by ID. Only the kernel can issue the actual network requests.

use super::{Document, Flow, Node, handle, lady_link};
use crate::prelude::*;
use crate::token::TagId;

const CSS: u8 = 1;
const SCRIPT: u8 = 2;
const IMAGE: u8 = 3;
const MAX_ASSETS: usize = 32;
const MAX_BYTES: usize = 128 * 1024;

unsafe extern "C" {
    fn lady_resource(id: u32, dst: *mut u8, capacity: u32) -> isize;
}

fn source(node: &Node) -> Option<(u8, &str)> {
    let tag = node.element.tag;
    if tag == TagId::for_name("img") {
        return Some((IMAGE, &node.src));
    }
    if tag == TagId::for_name("script") {
        let mime = node.script_type.trim();
        if mime.is_empty()
            || [
                "text/javascript",
                "application/javascript",
                "application/ecmascript",
                "text/ecmascript",
            ]
            .iter()
            .any(|s| mime.eq_ignore_ascii_case(s))
        {
            return Some((SCRIPT, &node.script_src));
        }
    }
    if tag == TagId::for_name("link") {
        let mut stylesheet = false;
        for keyword in node.rel.split_ascii_whitespace() {
            if keyword.eq_ignore_ascii_case("alternate") {
                return None;
            }
            stylesheet |= keyword.eq_ignore_ascii_case("stylesheet");
        }
        if stylesheet {
            return Some((CSS, &node.href));
        }
    }
    None
}

// Input is a serialized HTTP(S) URL produced by LibURL. It has a lower-case
// scheme and host, no credentials and no explicit default port.
fn origin(url: &str) -> Option<&str> {
    let host = url
        .strip_prefix("https://")
        .or_else(|| url.strip_prefix("http://"))?;
    let path = host.find(['/', '?', '#']).unwrap_or(host.len());
    Some(&url[..url.len() - host.len() + path])
}

fn attach(node: &mut Node, id: u8, kind: u8, budget: &mut usize) {
    node.resource = Some(id);
    // SAFETY: Passing null queries the response length, and all subsequent
    // copies receive an initialized buffer of exactly the indicated capacity.
    let size = unsafe { lady_resource(id.into(), core::ptr::null_mut(), 0) };
    if size <= 0 || size as usize > MAX_BYTES {
        return;
    }
    if kind == IMAGE {
        let mut dims = [0u8; 8];
        if size == 8 && unsafe { lady_resource(id.into(), dims.as_mut_ptr(), 8) } == 8 {
            let width = i32::from_le_bytes(dims[..4].try_into().unwrap());
            let height = i32::from_le_bytes(dims[4..].try_into().unwrap());
            if (1..=4096).contains(&width) && (1..=4096).contains(&height) {
                // Preserve explicit HTML dimensions. A single dimension
                // scales the other one according to the intrinsic ratio.
                match (node.image_width, node.image_height) {
                    (0, 0) => {
                        node.image_width = width;
                        node.image_height = height;
                    }
                    (w, 0) => node.image_height = ((w * height + width / 2) / width).clamp(1, 8192),
                    (0, h) => node.image_width = ((h * width + height / 2) / height).clamp(1, 8192),
                    _ => (),
                }
            }
        }
    } else if size as usize <= *budget {
        *budget -= size as usize;
        let mut raw = vec![0; size as usize];
        if unsafe { lady_resource(id.into(), raw.as_mut_ptr(), size as u32) } == size {
            let bytes = raw.strip_prefix(b"\xef\xbb\xbf").unwrap_or(&raw);
            node.external = String::from_utf8_lossy(bytes).into_owned();
        }
    }
}

pub(super) fn load(doc: &mut Document, address: &str, metadata: &mut Vec<u8>) {
    // Local documents never trigger network activity.
    let Some(page) = vibe_url::resolve(address, address) else {
        return;
    };
    let Some(page_origin) = origin(&page) else {
        return;
    };

    // Determine the first connected base element before resolving references.
    // Detached template content is never visited.
    let mut pending = vec![handle(0)];
    let mut candidates = Vec::new();
    let mut base = None;
    while let Some(id) = pending.pop() {
        let node = &doc[id];
        if node.flow == Flow::Base && base.is_none() && !node.href.is_empty() {
            base = Some(id);
        }
        if candidates.len() < 512 && source(node).is_some_and(|(_, raw)| !raw.is_empty()) {
            candidates.push(id);
        }
        pending.extend(node.children.iter().rev());
    }
    let base = base.and_then(|id| vibe_url::resolve(&page, &doc[id].href));
    let base = base.as_deref().unwrap_or(&page);
    let mut requested: Vec<(u8, String)> = Vec::new();
    // Bound total text retained, including repeated references to one file.
    let mut budget = 2 * 1024 * 1024;
    for id in candidates {
        let Some((kind, raw)) = source(&doc[id]) else {
            continue;
        };
        let Some(mut url) = vibe_url::resolve(base, raw.trim()) else {
            continue;
        };
        if let Some(end) = url.find('#') {
            url.truncate(end);
        }
        if origin(&url) != Some(page_origin) || !unsafe { lady_link(url.as_ptr(), url.len()) } {
            continue;
        }
        let index = match requested.iter().position(|(k, u)| kind == *k && url == *u) {
            Some(index) => index,
            None if requested.len() == MAX_ASSETS => continue,
            None => {
                let index = requested.len();
                // Resource record in the display list. Only the resource kind,
                // index, byte count and trailing URL are meaningful.
                let mut header = [0u8; 40];
                header[0] = 7;
                header[1] = kind;
                header[30..32].copy_from_slice(&(index as u16).to_le_bytes());
                header[36..40].copy_from_slice(&(url.len() as u32).to_le_bytes());
                metadata.extend_from_slice(&header);
                metadata.extend_from_slice(url.as_bytes());
                requested.push((kind, url));
                index
            }
        };
        attach(&mut doc[id], index as u8, kind, &mut budget);
    }
}
