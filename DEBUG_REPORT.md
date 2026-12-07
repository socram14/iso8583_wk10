# Debug Report

## 1. Initial Observable Symptom

The project is a C++ payment gateway application.

The initial investigation focused on a potential transaction logging issue involving the direction assigned to ISO 8583 messages.

The gateway was configured and built using CMake in Debug mode:

```bash
cmake -S gateway -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j2
```

The application was launched with the following arguments:

```bash
./build/gateway 0.0.0.0:8500 127.0.0.1:8600
```

An initial execution with an additional argument produced the usage message and exited with status code 2. Running it with the two required arguments started the gateway successfully.

During execution, the gateway logged a local decline:

```text
[gateway] Listening on 0.0.0.0:8500
[gateway] local decline MTI=0100 code=61 elapsed_ms=0
```

The investigation then focused on how requests and responses were recorded by `Session::record_transaction()`.

## 2. GDB Commands and Observed Evidence

The application was compiled in Debug mode and executed using GDB:

```bash
gdb ./build/gateway
```

The following arguments were configured:

```gdb
set args 0.0.0.0:8500 127.0.0.1:8600
```

Useful breakpoints were established:

```gdb
break main
break record_transaction
```

The application was started with:

```gdb
run
```

GDB successfully stopped at `main()`:

```text
Breakpoint 1, main (argc=3, argv=...)
at /root/gateway/src/main.cpp:24
```

Execution continued until `Session::record_transaction()` was reached.

The function arguments were inspected using:

```gdb
info args
```

The first observed message had:

```text
msg.mti = "0100"
direction = "request"
```

After continuing execution, another message was observed:

```text
msg.mti = "0110"
direction = "request"
```

This was particularly relevant because MTI `0110` represents a response, but the direction argument was still `"request"`.

The following commands were also useful during the investigation:

```gdb
finish
step
continue
info args
```

To locate all calls to the function, the source code was searched with:

```bash
grep -rn "record_transaction" gateway/src/
```

The search identified several calls in `session.cpp`, including:

```cpp
record_transaction(request, "request");
record_transaction(response, "request");
```

This provided evidence of a potentially incorrect direction argument when recording the response.

## 3. Root Cause and Correction

The root cause was an incorrect direction label passed to `Session::record_transaction()` in `gateway/src/session.cpp`, at line 303.

The original code was:

```cpp
record_transaction(response, "request");
```

The problem was that the `response` message was being recorded with the direction `"request"` instead of `"response"`.

This was confirmed during GDB debugging, where the function received a message with MTI `0110` (a response) while its direction argument was `"request"`.

The correction required changing only the direction argument:

```cpp
record_transaction(response, "response");
```

No other source code changes were necessary.

This correction ensures that response messages are recorded with the correct direction, maintaining consistency between the ISO 8583 message type and its transaction log classification.

## 4. Final Test Results

After applying the correction, the project was rebuilt and tested.

### Build

Command:

```bash
cmake --build build -j2
```

The project compiled successfully, including the gateway, database, ISO 8583 parser, and parser test targets.

### CTest

Command:

```bash
ctest --test-dir build --output-on-failure
```

Result:

```text
1/1 Test #1: parser_complete ... Passed

100% tests passed, 0 tests failed out of 1
```

### Supplied Acceptance Checks

Both supplied acceptance scenarios were executed successfully.

**Normal scenario:**

Command:

```bash
python3 week11/day01/test_acceptance.py build/gateway gateway/schema.sql --scenario normal
```

Result:

```text
PASS normal: ISO responses, routing and persistence
```

**Local scenario:**

Command:

```bash
python3 week11/day01/test_acceptance.py build/gateway gateway/schema.sql --scenario local
```

Result:

```text
PASS local: ISO responses, routing and persistence
```

### Conclusion

The final build completed successfully, all CTest tests passed, and both supplied acceptance scenarios passed.

The correction ensures that response messages are recorded using the correct `"response"` direction label instead of `"request"`.

All observed final test results indicate that the correction behaves as expected.


## Complet Log
root@72f36ff0fb8f:~# cmake -S gateway -B build -DCMAKE_BUILD_TYPE=Debug
-- The CXX compiler identification is GNU 12.2.0
-- Detecting CXX compiler ABI info
-- Detecting CXX compiler ABI info - done
-- Check for working CXX compiler: /usr/bin/c++ - skipped
-- Detecting CXX compile features
-- Detecting CXX compile features - done
-- Performing Test CMAKE_HAVE_LIBC_PTHREAD
-- Performing Test CMAKE_HAVE_LIBC_PTHREAD - Success
-- Found Threads: TRUE  
-- Found SQLite3: /usr/include (found version "3.40.1") 
-- Configuring done
-- Generating done
-- Build files have been written to: /root/build
root@72f36ff0fb8f:~# cmake --build build -j2
[  9%] Building CXX object CMakeFiles/iso8583_parser.dir/src/iso8583_parser.cpp.o
[ 18%] Building CXX object CMakeFiles/database.dir/src/database.cpp.o
[ 27%] Linking CXX static library libdatabase.a
[ 36%] Linking CXX static library libiso8583_parser.a
[ 36%] Built target iso8583_parser
[ 36%] Built target database
[ 45%] Building CXX object CMakeFiles/test_parser.dir/tests/test_parser.cpp.o
[ 54%] Building CXX object CMakeFiles/gateway.dir/src/main.cpp.o
[ 63%] Linking CXX executable test_parser
[ 63%] Built target test_parser
[ 72%] Building CXX object CMakeFiles/gateway.dir/src/gateway.cpp.o
[ 81%] Building CXX object CMakeFiles/gateway.dir/src/session.cpp.o
[ 90%] Building CXX object CMakeFiles/gateway.dir/src/logger.cpp.o
[100%] Linking CXX executable gateway
[100%] Built target gateway
root@72f36ff0fb8f:~# ctest --test-dir build --output-on-failure
Internal ctest changing into directory: /root/build
Test project /root/build
    Start 1: parser_complete
1/1 Test #1: parser_complete ..................   Passed    0.02 sec

100% tests passed, 0 tests failed out of 1

Total Test time (real) =   0.05 sec
root@72f36ff0fb8f:~# gdb ./build/gateway 
GNU gdb (Debian 13.1-3) 13.1
Copyright (C) 2023 Free Software Foundation, Inc.
License GPLv3+: GNU GPL version 3 or later <http://gnu.org/licenses/gpl.html>
This is free software: you are free to change and redistribute it.
There is NO WARRANTY, to the extent permitted by law.
Type "show copying" and "show warranty" for details.
This GDB was configured as "x86_64-linux-gnu".
Type "show configuration" for configuration details.
For bug reporting instructions, please see:
<https://www.gnu.org/software/gdb/bugs/>.
Find the GDB manual and other documentation resources online at:
    <http://www.gnu.org/software/gdb/documentation/>.

For help, type "help".
Type "apropos word" to search for commands related to "word"...
Reading symbols from ./build/gateway...
(gdb) set args 0.0.0.0:8500 127.0.0.1:8600 run
(gdb) run
Starting program: /root/build/gateway 0.0.0.0:8500 127.0.0.1:8600 run
warning: Error disabling address space randomization: Operation not permitted
[Thread debugging using libthread_db enabled]
Using host libthread_db library "/lib/x86_64-linux-gnu/libthread_db.so.1".
Usage: gateway LISTEN_IPV4:PORT AUTHORIZER_IPV4:PORT
[Inferior 1 (process 3742) exited with code 02]
(gdb) run
Starting program: /root/build/gateway 0.0.0.0:8500 127.0.0.1:8600 run
warning: Error disabling address space randomization: Operation not permitted
[Thread debugging using libthread_db enabled]
Using host libthread_db library "/lib/x86_64-linux-gnu/libthread_db.so.1".
Usage: gateway LISTEN_IPV4:PORT AUTHORIZER_IPV4:PORT
[Inferior 1 (process 4774) exited with code 02]
(gdb) run
Starting program: /root/build/gateway 0.0.0.0:8500 127.0.0.1:8600 run
warning: Error disabling address space randomization: Operation not permitted
[Thread debugging using libthread_db enabled]
Using host libthread_db library "/lib/x86_64-linux-gnu/libthread_db.so.1".
Usage: gateway LISTEN_IPV4:PORT AUTHORIZER_IPV4:PORT
[Inferior 1 (process 5597) exited with code 02]
(gdb) set args 0.0.0.0:8500 127.0.0.1:8600
(gdb) run
Starting program: /root/build/gateway 0.0.0.0:8500 127.0.0.1:8600
warning: Error disabling address space randomization: Operation not permitted
[Thread debugging using libthread_db enabled]
Using host libthread_db library "/lib/x86_64-linux-gnu/libthread_db.so.1".
[gateway] Listening on 0.0.0.0:8500
[New Thread 0x7ab9cf1326c0 (LWP 6040)]
[gateway] local decline MTI=0100 code=61 elapsed_ms=0
[Thread 0x7ab9cf1326c0 (LWP 6040) exited]
break main
^C 
Thread 1 "gateway" received signal SIGINT, Interrupt.
0x00007ab9cf32272f in accept () from /lib/x86_64-linux-gnu/libc.so.6
(gdb) break main
Breakpoint 1 at 0x61cca39722e5: file /root/gateway/src/main.cpp, line 24.
(gdb) break record_transaction
Breakpoint 2 at 0x61cca3986feb: file /root/gateway/src/session.cpp, line 56.
(gdb) run
The program being debugged has been started already.
Start it from the beginning? (y or n) y
Starting program: /root/build/gateway 0.0.0.0:8500 127.0.0.1:8600
warning: Error disabling address space randomization: Operation not permitted
[Thread debugging using libthread_db enabled]
Using host libthread_db library "/lib/x86_64-linux-gnu/libthread_db.so.1".

Breakpoint 1, main (argc=3, argv=0x7fff5ca31ef8) at /root/gateway/src/main.cpp:24
24          if(argc!=3) { std::cerr << "Usage: gateway LISTEN_IPV4:PORT AUTHORIZER_IPV4:PORT\n"; return 2; }
(gdb) continue &
Continuing.
(gdb) [gateway] Listening on 0.0.0.0:8500
[New Thread 0x7ef01cf286c0 (LWP 7205)]
[Switching to Thread 0x7ef01cf286c0 (LWP 7205)]

Thread 2 "gateway" hit Breakpoint 2, payment_gateway::Session::record_transaction (this=0x7ef018000cd0, msg=..., direction=0x63a186404ac8 "request") at /root/gateway/src/session.cpp:56
56          if(!database_)return;
info args
this = 0x7ef018000cd0
msg = @0x7ef01cf23d80: {mti = "0100", present = {_M_elems = {false, false, true, false, true, false, false, false, false, false, false, true, false, true, false <repeats 23 times>, true, false, 
      false, false, false, true, false <repeats 86 times>}}, fields = {_M_elems = {"", "", "4", '1' <repeats 15 times>, "", "000001000000", "", "", "", "", "", "", "005001", "", "1207", "", "", "", 
      "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "000000005001", "", "", "", "", "MERCHANT0000001", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", 
      "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", 
      "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", ""}}}
direction = 0x63a186404ac8 "request"
(gdb) finish
Run till exit from #0  payment_gateway::Session::record_transaction (this=0x7ef018000cd0, msg=..., direction=0x63a186404ac8 "request") at /root/gateway/src/session.cpp:56
payment_gateway::Session::start (this=0x7ef018000cd0) at /root/gateway/src/session.cpp:303
303                         record_transaction(response,"request");
(gdb) info args
this = 0x7ef018000cd0
(gdb) step

Thread 2 "gateway" hit Breakpoint 2, payment_gateway::Session::record_transaction (this=0x7ef018000cd0, msg=..., direction=0x63a186404ac8 "request") at /root/gateway/src/session.cpp:56
56          if(!database_)return;
(gdb) info args
this = 0x7ef018000cd0
msg = @0x7ef01cf24e50: {mti = "0110", present = {_M_elems = {false <repeats 11 times>, true, false, true, false <repeats 23 times>, true, false, true, false <repeats 89 times>}}, fields = {
    _M_elems = {"", "", "", "", "", "", "", "", "", "", "", "005001", "", "1207", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "000000005001", "", "61", 
      "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", 
      "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", ""}}}
direction = 0x63a186404ac8 "request"
(gdb) shell grep -rn "record_transaction" gateway/s
schema.sql  src/        
(gdb) shell grep -rn "record_transaction" gateway/src/
gateway/src/session.cpp:55:void Session::record_transaction(const ParsedMessage& msg, const char* direction) {
gateway/src/session.cpp:138:            try { record_transaction(message,direction); }
gateway/src/session.cpp:302:                    record_transaction(request,"request");
gateway/src/session.cpp:303:                    record_transaction(response,"request");
gateway/src/session.cpp:318:            try { record_transaction(request,"request"); }
gateway/src/session.cpp:340:                record_transaction(response,"response");
(gdb) 