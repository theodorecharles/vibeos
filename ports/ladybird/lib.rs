//! The VibeOS process supplies the allocator, file access and a TreeHost.
//! The actual HTML tokenizer, entities and tree construction are Ladybird's.
#![no_std]

#[macro_use]
extern crate alloc;

// Use the upstream Rust sources directly with the facilities that exist on
// this single-threaded, freestanding target. No libc or Rust std runtime.
extern crate self as ak;
extern crate self as liballocator;
extern crate self as std;
pub use alloc::vec::Vec as Vector;
pub use alloc::{borrow, rc, vec};
pub use core::{cell, ffi, fmt, hash, marker, mem, ops, ptr, slice, str};
pub mod collections {
    pub use alloc::collections::{BTreeMap as HashMap, VecDeque};
}
mod prelude {
    pub use crate::InsertMany;
    pub use alloc::borrow::ToOwned;
    pub use alloc::boxed::Box;
    pub use alloc::string::{String, ToString};
    pub use alloc::vec::Vec;
}

// Adapter for liballocator::Vector's bulk insertion API.
pub trait InsertMany<T> {
    fn insert_many(&mut self, offset: usize, input: impl Iterator<Item = T>);
}
impl<T> InsertMany<T> for Vector<T> {
    fn insert_many(&mut self, offset: usize, input: impl Iterator<Item = T>) {
        self.splice(offset..offset, input);
    }
}

struct Local<T>(cell::RefCell<T>);
// SAFETY: Each image runs once, in one VibeOS user thread. Only that
// thread can access its own process's spare attribute vectors.
unsafe impl<T> Sync for Local<T> {}
impl<T> Local<T> {
    fn with_borrow_mut<R>(&self, f: impl FnOnce(&mut T) -> R) -> R {
        f(&mut self.0.borrow_mut())
    }
}
macro_rules! thread_local {
    ($(static $name:ident: RefCell<$t:ty> = $init:expr;)*) => {
        $(static $name: crate::Local<$t> = crate::Local($init);)*
    };
}

#[allow(dead_code, unused_imports, unused_macros)]
mod upstream {
    pub mod block;
    pub mod character_types;
    pub mod code_units;
    pub mod entities;
    pub mod known_names;
    pub mod lexer;
    pub mod parser;
    pub mod scan;
    pub mod token;
    pub mod tokenizer;
    pub mod unicode_utils;
    pub mod utf16_view;
}
pub use upstream::utf16_view::Utf16View;
use upstream::*;

mod css_tokenizer {
    pub use crate::Utf16View as TokenizerInput;
}
mod document;
mod style;

unsafe extern "C" {
    fn lady_alloc(bytes: usize, alignment: usize) -> *mut u8;
    fn lady_free(ptr: *mut u8, bytes: usize, alignment: usize);
    fn lady_abort() -> !;
}

struct Heap;
unsafe impl core::alloc::GlobalAlloc for Heap {
    unsafe fn alloc(&self, layout: core::alloc::Layout) -> *mut u8 {
        unsafe { lady_alloc(layout.size(), layout.align()) }
    }
    unsafe fn dealloc(&self, ptr: *mut u8, layout: core::alloc::Layout) {
        unsafe { lady_free(ptr, layout.size(), layout.align()) }
    }
}
#[global_allocator]
static ALLOCATOR: Heap = Heap;

#[panic_handler]
fn panic(_: &core::panic::PanicInfo) -> ! {
    unsafe { lady_abort() }
}

// The installed Rust alloc archive is built to support unwinding. Some of
// its cleanup paths survive LTO. VibeOS processes always abort on panic
// and have neither a stack unwinder nor cross-language exceptions.
#[unsafe(no_mangle)]
extern "C" fn rust_eh_personality() -> ! {
    unsafe { lady_abort() }
}
#[unsafe(no_mangle)]
extern "C" fn _Unwind_Resume(_: *mut ffi::c_void) -> ! {
    unsafe { lady_abort() }
}
