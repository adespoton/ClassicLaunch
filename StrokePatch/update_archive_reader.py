#!/usr/bin/env python3
import pathlib

p = pathlib.Path('/Users/ludgates/Projects/StrokePlot/core/src/lib.rs')
text = p.read_text()

old = '''/// An object-reference token read from an MFC archive stream. The raw u16 value is
/// preserved as-is; mapping to an object-table index is left to the caller because
/// archive refs and primitive u16s cannot be statically distinguished.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct ArchiveRef(pub u16);

/// A bounded reader over an MFC archive token stream for a single serialized object.
/// Reads tokens sequentially at a cursor, returning None when the payload is exhausted.
#[derive(Debug, Clone)]
pub struct ArchiveReader<'a> {
    payload: &'a [u8],
    pos: usize,
}

impl<'a> ArchiveReader<'a> {
    pub fn new(payload: &'a [u8]) -> Self {
        Self { payload, pos: 0 }
    }
    pub fn position(&self) -> usize {
        self.pos
    }
    pub fn seek(&mut self, at: usize) {
        self.pos = at.min(self.payload.len());
    }
    pub fn read_u8(&mut self) -> Option<u8> {
        if self.pos + 1 > self.payload.len() { return None; }
        let b = self.payload[self.pos];
        self.pos += 1;
        Some(b)
    }
    pub fn read_u16(&mut self) -> Option<u16> {
        if self.pos + 2 > self.payload.len() { return None; }
        let v = u16::from_le_bytes([
            self.payload[self.pos], self.payload[self.pos + 1],
        ]);
        self.pos += 2;
        Some(v)
    }
    pub fn read_archive_ref(&mut self) -> Option<ArchiveRef> {
        self.read_u16().map(ArchiveRef)
    }
    pub fn read_f64(&mut self) -> Option<f64> {
        if self.pos + 8 > self.payload.len() { return None; }
        let v = f64::from_le_bytes([
            self.payload[self.pos], self.payload[self.pos + 1],
            self.payload[self.pos + 2], self.payload[self.pos + 3],
            self.payload[self.pos + 4], self.payload[self.pos + 5],
            self.payload[self.pos + 6], self.payload[self.pos + 7],
        ]);
        self.pos += 8;
        Some(v)
    }
}'''

new = '''/// An object-reference token read from an MFC archive stream.
///
/// MFC archive ref encoding (E-043):
/// - u16 == 0x0000 -> NULL reference (no target object)
/// - u16 & 0x8000 != 0 -> object reference; low 15 bits are the object-table index,
///   high bit set indicates a "repeat" reference (same object referenced again)
/// - u16 == 0x7FFF -> extended reference; followed by a u32 object-table index
///
/// `raw` preserves the wire value; callers use `ArchiveReader::decode_ref()` for
/// interpretation. Mapping to an object-table index is left to the caller because
/// archive refs and primitive u16s cannot be statically distinguished at the byte level.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct ArchiveRef {
    /// Raw u16 value from the archive stream.
    pub raw: u16,
}

/// Decoded interpretation of an ArchiveRef per MFC archive encoding rules.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ArchiveRefKind {
    /// Null reference (no target object).
    Null,
    /// Direct object-table reference; `index` is the target object index.
    Direct { index: usize },
    /// Extended reference; `index` follows as a u32 after the 0x7FFF marker.
    Extended,
}

/// A bounded reader over an MFC archive token stream for a single serialized object.
/// Reads tokens sequentially at a cursor, returning None when the payload is exhausted.
#[derive(Debug, Clone)]
pub struct ArchiveReader<'a> {
    payload: &'a [u8],
    pos: usize,
}

impl<'a> ArchiveReader<'a> {
    pub fn new(payload: &'a [u8]) -> Self {
        Self { payload, pos: 0 }
    }
    pub fn position(&self) -> usize {
        self.pos
    }
    pub fn seek(&mut self, at: usize) {
        self.pos = at.min(self.payload.len());
    }
    /// Peek at the next u16 without advancing the cursor.
    pub fn peek_u16(&self) -> Option<u16> {
        if self.pos + 2 > self.payload.len() {
            return None;
        }
        Some(u16::from_le_bytes([
            self.payload[self.pos], self.payload[self.pos + 1],
        ]))
    }
    pub fn read_u8(&mut self) -> Option<u8> {
        if self.pos + 1 > self.payload.len() { return None; }
        let b = self.payload[self.pos];
        self.pos += 1;
        Some(b)
    }
    pub fn read_u16(&mut self) -> Option<u16> {
        if self.pos + 2 > self.payload.len() { return None; }
        let v = u16::from_le_bytes([
            self.payload[self.pos], self.payload[self.pos + 1],
        ]);
        self.pos += 2;
        Some(v)
    }
    /// Read one object-reference token and preserve its raw u16 wire value.
    /// Returns None when the payload is exhausted before the token can be read.
    pub fn read_archive_ref(&mut self) -> Option<ArchiveRef> {
        self.read_u16().map(|raw| ArchiveRef { raw })
    }
    /// Decode an ArchiveRef into its MFC archive kind. Extended refs require
    /// reading the following u32; callers must ensure the reader cursor is
    /// positioned at the 0x7FFF marker before calling this.
    pub fn decode_ref(ref_: ArchiveRef) -> ArchiveRefKind {
        let raw = ref_.raw;
        if raw == 0x0000 {
            ArchiveRefKind::Null
        } else if raw == 0x7FFF {
            ArchiveRefKind::Extended
        } else if raw & 0x8000 != 0 {
            ArchiveRefKind::Direct { index: (raw & 0x7FFF) as usize }
        } else {
            ArchiveRefKind::Direct { index: raw as usize }
        }
    }
    /// Read an extended object-reference index (u32) following a 0x7FFF marker.
    /// The caller must have already consumed the 0x7FFF token.
    pub fn read_extended_index(&mut self) -> Option<u32> {
        if self.pos + 4 > self.payload.len() {
            return None;
        }
        let v = u32::from_le_bytes([
            self.payload[self.pos], self.payload[self.pos + 1],
            self.payload[self.pos + 2], self.payload[self.pos + 3],
        ]);
        self.pos += 4;
        Some(v)
    }
    pub fn read_f64(&mut self) -> Option<f64> {
        if self.pos + 8 > self.payload.len() { return None; }
        let v = f64::from_le_bytes([
            self.payload[self.pos], self.payload[self.pos + 1],
            self.payload[self.pos + 2], self.payload[self.pos + 3],
            self.payload[self.pos + 4], self.payload[self.pos + 5],
            self.payload[self.pos + 6], self.payload[self.pos + 7],
        ]);
        self.pos += 8;
        Some(v)
    }
}'''

if old not in text:
    print("ERROR: old text not found in file")
    # Debug: show what's around ArchiveRef
    idx = text.find('ArchiveRef')
    if idx >= 0:
        print(f"Found 'ArchiveRef' at position {idx}")
        print(repr(text[idx:idx+200]))
    exit(1)

text = text.replace(old, new, 1)
p.write_text(text)
print(f"Replacement successful. File size: {len(text)} bytes")
