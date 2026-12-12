// normnorm-filter: one line of text in, its spoken form out (one line), until EOF.
// Run by tts-normalize (common/tts-normalize.py) for "TextNormalizationEngine normnorm".
// Copyright (C) 2026 Grigory Tuboltsev, SPDX-License-Identifier: GPL-3.0-or-later
use std::io::{self, BufRead, Write};
use std::panic::{catch_unwind, AssertUnwindSafe};

fn main() {
    let n = normnorm::Normalizer::new();
    let stdin = io::stdin();
    let mut input = stdin.lock();
    let mut out = io::stdout().lock();
    let mut buf = Vec::new();
    loop {
        buf.clear();
        match input.read_until(b'\n', &mut buf) {
            Ok(0) | Err(_) => break,
            Ok(_) => {}
        }
        while matches!(buf.last(), Some(b'\n' | b'\r')) {
            buf.pop();
        }
        let line = String::from_utf8_lossy(&buf).into_owned();
        // a panic in the normalizer gives the text back as it was
        let spoken = catch_unwind(AssertUnwindSafe(|| n.normalize(&line).into_owned())).unwrap_or(line);
        let one: String = spoken.chars().map(|c| if matches!(c, '\n' | '\r' | '\t') { ' ' } else { c }).collect();
        if out.write_all(one.as_bytes()).and_then(|_| out.write_all(b"\n")).and_then(|_| out.flush()).is_err() {
            break;
        }
    }
}
