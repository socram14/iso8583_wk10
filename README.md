# Week 10, Day 3 — ISO 8583 Parser (C++17)

This repository begins with the **completed Day 2 TCP gateway**. Its networking
code is provided so that you can concentrate on the ISO 8583 message parser.

## What you receive

- `include/iso8583_parser.hpp`: the complete public class interface and its contracts.
- `src/iso8583_parser.cpp`: function bodies with numbered `TODO` markers.
- `include/{session,gateway,logger}.hpp` and corresponding `.cpp` files:
  the working Day 2 reference gateway.
- `CMakeLists.txt`: builds the gateway and the standalone parser library.
- `tests/parser_tests.cpp`: public tests for the parser.
- `Day_03_Student_Worksheet.md`: assignment and five secure-coding questions.

## Build

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

The starter **compiles**, but the parser tests intentionally fail until the
`TODO` implementations are complete.

## Important boundaries

1. The parser receives an entire ISO **payload**. Do not include the two-byte
   TCP length header in `Iso8583Parser::parse()`.
2. Use the NIBSS POS Interface v1.16 specification supplied in the lab.
   Never assume that another ISO 8583 profile has identical field formats.
   The [official NIBSS specification](https://nibss-plc.com.ng/wp-content/uploads/2023/03/pos-interface-specification-ver-1-161.pdf)
   is also available online.
3. The bitmap in this exercise uses 16 ASCII hexadecimal characters per
   64-bit bitmap. Support primary and secondary bitmaps.
4. Only decode fields. No Luhn checks, authorization logic, SQL, or response
   generation is required today.
5. Do not silently accept truncated data, unknown fields or leftover bytes.
   Throw `ParseError` and do not return partial results.
6. The Day 2 gateway continues forwarding bytes unchanged. The parser is a
   separate component; do not modify transaction contents while parsing.

Keep the given class and function signatures. Automated grading calls them
directly, so replacing the interface will make otherwise working code harder
to grade.

## Questions
Answer in your own words. Each question is worth 5 points.

**Question 1**  
A FIXED field contains only five bytes, but its specification requires six. Why is it unsafe to call `substr(offset, 6)` without first checking the remaining length? Describe a safe bounds check.

**Answer:**
Calling `substr(offset, 6)` without checking can try to read more bytes than are available. This can cause the parser to accept incomplete data or fail unexpectedly.
A safe check look like this:

```cpp
if (offset > wire.size() || 6 > wire.size() - offset)
    throw ParseError("Truncated field");
```
**Question 2**  
Why can `if (offset + length > wire.size())` be an unsafe bounds check when `offset` and `length` use `std::size_t`? Write an equivalent check that avoids integer overflow.

**Answer:**
Because `std::size_t` is an unsigned type, adding two large values can cause integer overflow. The result could be smaller than expected, making the check incorrect.
A safe check look like this:

```cpp
if (offset > wire.size() || length > wire.size() - offset)
    throw ParseError("Truncated field");
```
**Question 3**  
A function copies 24 incoming bytes into char buffer[16]. Explain the memory-safety violation and how memory corruption might, under some conditions, lead to arbitrary code execution. Name one coding-level defense.

**Answer:**
This causes a buffer overflow because the buffer only has space for 16 bytes, but 24 bytes are being copied. This can overwrite nearby memory and potentially modify important program data or control information, which under certain conditions could lead to arbitrary code execution.
One defense is to check the input length before copying and never copy more bytes than the buffer can hold.
**Question 4**  
A parser allocates std::vector<char> buffer(32) and then calls std::memcpy(buffer.data(), input, declared_length), where declared_length comes from the incoming message. Identify the buffer overflow risk and explain which checks must happen before the copy.

**Answer:**
The risk is that declared_length could be greater than the vector's capacity of 32 bytes, causing a buffer overflow. Before copying, we must check that the declared length does not exceed the buffer size and that the input actually contains that many bytes.

**Question 5**  
A developer writes std::printf(received_text) to log an ISO 8583 field. Explain how an attacker could abuse this format-string injection mistake. Why is std::printf("%s", received_text) safer, and what additional precautions are needed when logging untrusted strings?

**Answer:**
An attacker could include format specifiers such as %x or %n in the incoming text. These can make printf read memory or even write to memory unexpectedly. Using std::printf("%s", received_text) is safer because the input is treated as text instead of a format string.
We should also validate untrusted input, limit its length, and avoid logging sensitive information.