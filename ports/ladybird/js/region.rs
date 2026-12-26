//! Fixed, page-aligned backing for the AK zone. The guest's alloc/free
//! pair recycles the whole block when parsing ends. None of the slices
//! returned by the zone can outlive the parse callback.
use alloc::alloc::{Layout, alloc, dealloc, handle_alloc_error};
use core::{ffi::CStr, ptr::NonNull};

pub enum Kind {
    ThreadWork,
}

pub struct Region {
    base: NonNull<u8>,
    layout: Layout,
    name: &'static CStr,
}

impl Region {
    pub fn new(size: usize, _: Kind, name: &'static CStr) -> Self {
        let layout = Layout::from_size_align(size.max(1), 4096).unwrap();
        // SAFETY: This nonzero layout is valid for the worker allocator.
        let base =
            NonNull::new(unsafe { alloc(layout) }).unwrap_or_else(|| handle_alloc_error(layout));
        Self { base, layout, name }
    }
    pub fn base(&self) -> NonNull<u8> {
        self.base
    }
    pub fn name(&self) -> &'static CStr {
        self.name
    }
    pub fn reserved(&self) -> usize {
        self.layout.size()
    }
    pub fn committed(&self) -> usize {
        self.reserved()
    }
    pub fn reserve(&mut self, size: usize) {
        assert!(size <= self.reserved());
    }
    pub fn commit(&mut self, size: usize) {
        assert!(size <= self.reserved());
    }
    pub fn decommit_past(&mut self, _: usize) {}
}

impl Drop for Region {
    fn drop(&mut self) {
        // SAFETY: The original layout and unique pointer are still paired.
        unsafe { dealloc(self.base.as_ptr(), self.layout) }
    }
}
