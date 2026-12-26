// Port of Ladybird's URL parsing and serialization to the VibeOS ELF64 runtime.
#![no_std]
extern crate alloc;
extern crate self as ak;
extern crate self as std;
pub use alloc::borrow;
pub use core::{char, fmt, hash, iter, net, ops, slice, str};
mod string_conversions;
pub use string_conversions::parse_ascii_digits;

#[allow(dead_code, unused_imports)]
mod url;

use alloc::string::String;

// Match the 512-byte (including terminator) URL field in kernel/net/net.h.
const MAX_BYTES: usize = 511;

fn supported(u: &url::Url) -> bool {
    matches!(u.scheme(), "http" | "https")
        && u.as_str().len() <= MAX_BYTES
        && !u.includes_credentials()
        && !u.has_empty_host()
        && u.port() != Some(0)
        && matches!(u.host_kind(), url::HostKind::Domain | url::HostKind::Ipv4)
        && u.serialized_host().is_some_and(|host| {
            host.bytes()
                .all(|b| b.is_ascii_alphanumeric() || b == b'.' || b == b'-')
        })
}

/// VibeOS supports only HTTP(S) with an ASCII hostname or IPv4 address.
pub fn resolve(base: &str, link: &str) -> Option<String> {
    if link.is_empty()
        || link.len() > MAX_BYTES
        || base.len() > MAX_BYTES
        || link.chars().any(char::is_control)
        || base.chars().any(char::is_control)
    {
        return None;
    }
    // Offline pages can link out, but cannot grant access to another file.
    if base == "about:vibeos" || base.get(..8).is_some_and(|s| s.eq_ignore_ascii_case("file:///")) {
        let target = url::basic_parse(link, url::BasicParseOptions::new())?;
        return supported(&target).then_some(target.serialization);
    }
    let parent = url::basic_parse(base, url::BasicParseOptions::new())?;
    if !supported(&parent) {
        return None;
    }
    let target = url::basic_parse(link, url::BasicParseOptions::new().base_url(&parent))?;
    supported(&target).then_some(target.serialization)
}
