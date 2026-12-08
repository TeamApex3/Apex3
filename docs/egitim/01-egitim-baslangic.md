# 01 - Getting Started and First Output

**Goal:** Learn the structure of an Apex3 file, basic grammar, and the first three canonical addresses (`io`, `conv`, `err`).

## 1. An Apex3 file

Apex3 is a language embedded in HTML. Code is written inside an `<apex3>` block; output is written with `io.write`.

```html
<!DOCTYPE html>
<apex3>
    io.write("Hello Apex3");
</apex3>
```

Run:

```bash
apex3 run merhaba.apex3
```

There is also a short output syntax: `<apex3= expression >` writes the value directly.

## 2. Grammar (not API)

| Construct | Example | Note |
|---|---|---|
| Variable | `let name = "Ada";` | no `var` |
| Function | `fn add(a, b) { return a + b; }` | no anonymous `fn`; give it a name |
| Condition | `if (x > 0) { ... } else { ... }` | braces are required |
| Loop | `for (let i = 0; i < 3; i = i + 1) { ... }` | `for (let x of arr)` also works |
| Switch | `switch (n) { case 1: ...; break; }` | `default` is supported |
| Cleanup | `defer io.write("done\n");` | runs when the function **exits** |
| Error | `try { ... } catch (e) { ... }` | `throw err.make("...")` |

## 3. First canonical addresses

#### io
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `io.write` | `(v)` | Writes a value as raw output (same as global `Write`) | `Write` |
#### conv
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `conv.int` | `(v)` | Converts a value to integer; errors if it cannot convert | `int` |
| `conv.len` | `(d)` | Returns the length of a string or array | `len` |
| `conv.str` | `(v)` | Converts a value to string | `str` |
#### err
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `err.make` | `(msg)` | Creates an `Error` value (name + message fields) | `Error` |
| `err.range` | `(msg)` | Creates a `RangeError` value | `RangeError` |
| `err.type` | `(msg)` | Creates a `TypeError` value | `TypeError` |

Notes:

- `conv.str(array)` shows arrays as `"Array"`; use `json.write(array)` to see the real content (lesson 05).
- Do not write `err.new`; `new` is a reserved keyword. Use `err.make`.
- Legacy `Write`, `str`, `len`, `Error` still work; just don't use them in new code.

## 4. Working example

```apex3
<apex3>
fn derecelendir(score) {
    defer io.write("[defer] derecelendir done\n");
    if (score >= 90) { return "A"; }
    if (score >= 50) { return "B"; }
    return "F";
}

let not = derecelendir(72);
io.write("Grade: " + not + "\n");
io.write("Length: " + conv.str(conv.len("Apex3")) + "\n");

try {
    throw err.type("score sayı değil");
} catch (e) {
    io.write("Error: " + e.name + " -> " + e.message + "\n");
}
</apex3>
```

Expected output:

```text
[defer] derecelendir done
Grade: B
Length: 5
Error: TypeError -> score sayı değil
```

## 5. Exercise

Write a function named `repeatText(s, n)`. Use `defer` to print `"done\n"`, repeat the text `n` times, and return it. Print the result length with `conv.len(...)`.

<details>
<summary>Solution</summary>

```apex3
<apex3>
fn tekrarla(s, n) {
    defer io.write("done\n");
    return text.repeat(s, n);
}
let out = tekrarla("ab", 3);
io.write(out + " -> " + conv.str(conv.len(out)) + "\n");
</apex3>
```

`text.repeat` is covered in lesson 03; it already works. Output: `ababab -> 6` and `done` at the top.

</details>

## Next lesson

[Arrays and testing](02-egitim-dizi.md) — process data with `arr.*` and write assertions with `test.*`.
