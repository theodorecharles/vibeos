// Bind Ladybird's unmodified LibWeb named character reference matcher to the
// freestanding reader. Both entities.rs and its tables come from Ladybird.
#![no_std]

#[allow(dead_code)]
mod entities;

/// The input starts immediately after an ampersand. Return the consumed byte
/// count excluding the ampersand. A second code point of zero means absent.
///
/// # Safety
/// The caller owns a readable input of length len and two writable u32s in out.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ladybird_match_entity(
    input: *const u8,
    len: u32,
    in_attribute: u32,
    out: *mut u32,
) -> u32 {
    let bytes = unsafe { core::slice::from_raw_parts(input, len as usize) };
    let mut matcher = entities::NamedCharacterReferenceMatcher::new();
    let mut n = 0;
    for &byte in bytes {
        if !matcher.try_consume_code_point(u32::from(byte)) {
            break;
        }
        n += 1;
    }
    let Some((first, second)) = matcher.code_points() else {
        return 0;
    };
    n -= matcher.overconsumed_code_points() as usize;
    // HTML treats semicolon-less matches before '=' or an alphanumeric
    // literally in attributes, e.g. the query parameter in "?x=0&copy=2".
    if in_attribute != 0
        && !matcher.last_match_ends_with_semicolon()
        && bytes
            .get(n)
            .is_some_and(|b| *b == b'=' || b.is_ascii_alphanumeric())
    {
        return 0;
    }
    unsafe {
        out.write(first);
        out.add(1).write(second);
    }
    n as u32
}
