# Kani solver limits

What to change when a Kani harness times out or ends with only Undetermined checks. The [Rust brief](rust-brief.md) gives the rules around it. The checker's `most unwound:` line ranks functions by how many loop iterations CBMC unrolled. Trace a listed function back to the call that reaches it before choosing what to stub.

## Code that stops the solver

CBMC builds a loop into the formula whenever a branch that depends on a symbolic value can reach it, even when the assumptions rule that branch out. A symbolic length that the assumptions keep past the end of a buffer returns an error before `String::from_utf8` runs, and the UTF-8 loop still grows the formula. With every input concrete, CBMC drops the branch it never takes. In agent runs on two crates, these stopped the solver most often:

- UTF-8 validation in `String::from_utf8` and `str::from_utf8`, which `most unwound:` names as `core::str::validations::run_utf8_validation`.
- `core::slice::memchr`, which `contains` on a byte slice calls.
- `std::fmt::format`, which `format!` calls, as in an error constructor that builds a message.
- `RandomState::new`, which `HashMap::new` calls. Without a stub, Kani cannot model the call that asks the system for random keys, and the harness fails an `unsupported_construct` check on it, on macOS a call to `CCRandomGenerateBytes`, even when the keys are concrete.
- Heap copies of a symbolic length, such as `to_vec`.
- Division of 128-bit values by a symbolic divisor, such as `div_ceil`.

Formatting can show up in `most unwound:` as `memchr_naive` or `do_count_chars`. In MaurUppi's writer harness, stubbing `memchr` still hit the five-minute timeout. Stubbing `std::fmt::format` let the harness pass in 28 seconds. [Downstream Kani results](https://github.com/michael-denyer/agent-formal-verify/pull/452#issuecomment-7471591935)

## Stubs

A stub of a standard-library function is an accepted assumption. Name it in the harness header with the property it leaves to the standard library, for example "assumes `String::from_utf8` accepts these bytes; UTF-8 validation is left to the standard library". For every stub that avoids a timeout or unwinding failure (not an unsupported construct such as `RandomState::new`), keep one unstubbed harness that calls the real function on a short concrete input, so the real standard-library path and any branch the stub removes are still checked.

When a stub's loop shows up under the replaced function's name, the `crate code` label comes from the stub's source path.

A stub never calls the function it replaces. Kani replaces that call too, so the stub calls itself until the unwind bound, the harness fails a `recursion` check, and the other checks end Undetermined. The verdict names the replaced function at the stub's own call, as in `recursion unwinding assertion in <alloc::string::String>::from_utf8 at src/lib.rs:11:13`.

Each of these stubs passed with Kani 0.68.0. `-Z stubbing` is already on in the checker.

```rust
// The property does not depend on the bytes being valid UTF-8.
fn from_utf8_stub(bytes: Vec<u8>) -> Result<String, std::string::FromUtf8Error> {
    Ok(unsafe { String::from_utf8_unchecked(bytes) })
}

// A plain byte loop with memchr's contract.
fn memchr_stub(x: u8, text: &[u8]) -> Option<usize> {
    let mut i = 0;
    while i < text.len() {
        if text[i] == x {
            return Some(i);
        }
        i += 1;
    }
    None
}

// The property does not read the message.
fn format_stub(_: std::fmt::Arguments<'_>) -> String {
    String::new()
}

// Fixed keys in place of the random ones the system supplies.
fn random_state_stub() -> std::hash::RandomState {
    unsafe { std::mem::transmute([0u64; 2]) }
}

#[kani::proof]
#[kani::unwind(9)]
#[kani::stub(std::string::String::from_utf8, from_utf8_stub)]
#[kani::stub(std::fmt::format, format_stub)]
fn name_length() {
    // ...
}

// Companion concrete harness without stubs: checks real `from_utf8` and `format!`.
#[kani::proof]
#[kani::unwind(9)]
fn name_concrete() {
    // short concrete inputs, no `#[kani::stub]`
}

#[kani::proof]
#[kani::unwind(7)]
#[kani::stub(core::slice::memchr::memchr, memchr_stub)]
fn zero_found() {
    // ...
}

#[kani::proof]
#[kani::unwind(20)]
#[kani::stub(std::hash::RandomState::new, random_state_stub)]
fn keys_counted() {
    // ...
}
```

The UTF-8 stub never returns `Err`, so an assertion on the error branch passes without being checked. Cover that branch with `kani::cover!`, which then fails as unsatisfiable, or check it in the harness that calls the real function.

The `RandomState` stub fixes one seed, so anything that depends on the seed, such as iteration order, is checked for that seed only; say so in the header. Its `transmute` relies on the private layout of `RandomState`, two `u64` keys, and stops compiling if that changes.

The UTF-8 and `RandomState` stubs use `unsafe`. Safe code cannot build a `RandomState` with fixed keys, and builds a `FromUtf8Error` only by calling the function the stub replaces. In a crate that forbids `unsafe`, forbid it outside Kani only, with `#![cfg_attr(not(kani), forbid(unsafe_code))]`, so the stubs compile in the harness module. The `memchr` stub is a plain loop and needs no `unsafe`.

A stub removes the loops, not the size of what they work on. The `RandomState` stub let a `HashMap` harness with one symbolic key pass, and one with two symbolic keys still did not finish within 180 s. Give the length or the count a concrete value, or a small symbolic range, when a stub is not enough.

## Keep the end of the input

When the input decides where each read ends, as in a decoder that reads fields in order, a fixed buffer of full length lets a harness finish, but no read ends exactly at the end of the input, and an off-by-one in the bounds check goes unseen. Take a prefix of symbolic length instead, and cover the read that ends at the boundary.

```rust
pub fn read_u16(buf: &[u8], pos: usize) -> Result<u16, ()> {
    if pos + 2 > buf.len() {
        return Err(());
    }
    Ok(u16::from_le_bytes([buf[pos], buf[pos + 1]]))
}

pub fn decode_pair(buf: &[u8]) -> Result<(u16, u16), ()> {
    Ok((read_u16(buf, 0)?, read_u16(buf, 2)?))
}

const BYTES: [u8; 6] = [1, 2, 3, 4, 5, 6];

#[kani::proof]
#[kani::unwind(2)]
fn pair_stops_at_end() {
    let len: usize = kani::any();
    kani::assume(len <= BYTES.len());
    let result = decode_pair(&BYTES[..len]);
    kani::cover!(len == 4 && result.is_ok());
    assert_eq!(result.is_ok(), len >= 4);
}
```

With Kani 0.68.0 this harness passes, and fails when the check `pos + 2 > buf.len()` becomes `>=`. A harness that calls `decode_pair(&BYTES)` on the whole buffer passes on both.
