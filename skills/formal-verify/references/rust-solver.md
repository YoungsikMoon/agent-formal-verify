# Kani solver limits

What to change when a Kani harness times out or ends with only Undetermined checks. The [Rust brief](rust-brief.md) gives the rules around it, and the checker's `most unwound:` line names the functions whose loops made the formula large.

## Code that stops the solver

CBMC builds every loop that a call can reach into the formula, even on a branch the input never takes. A declared length past the end of a buffer can return an error before `String::from_utf8` runs, and the UTF-8 loop still grows the formula. In agent runs on two crates, these stopped the solver most often:

- UTF-8 validation in `String::from_utf8` and `str::from_utf8`, which `most unwound:` names as `core::str::validations::run_utf8_validation`.
- `core::slice::memchr`, which `contains` on a byte slice calls.
- `std::fmt::format`, which `format!` calls, as in an error constructor that builds a message.
- `RandomState::new`, which `HashMap::new` calls. Without a stub, Kani cannot model the random keys it asks the system for, and the harness ends with a `missing_definition` check.
- Heap copies of a symbolic length, such as `to_vec`.
- Division of 128-bit values by a symbolic divisor, such as `div_ceil`.

## Stubs

A stub of a standard-library function is an accepted assumption. Name it in the harness header with the property it leaves to the standard library, for example "assumes `String::from_utf8` accepts these bytes; UTF-8 validation is left to the standard library". Keep one harness that calls the real function on a short concrete input, so the branch the stub removes is still checked.

A stub never calls the function it replaces. Kani replaces that call too, so the stub calls itself until the unwind bound, the harness fails a `recursion` check, and the other checks end Undetermined.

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

The UTF-8 and `RandomState` stubs use `unsafe`. In a crate that forbids `unsafe`, write a plain loop with the same contract, as the `memchr` stub does, or give the input a concrete value.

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
