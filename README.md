# Week 11 — Day 2: Network troubleshooting

Read the worksheet before starting. Use Linux or WSL2. Install CMake, a C++17 compiler, Boost headers, SQLite development headers, Python 3, GDB, strace and iproute2. Use synthetic lab data only.

From this directory, prepare the environment:

```sh
python3 -m venv .venv
. .venv/bin/activate
python -m pip install -r simulator/requirements.txt
cmake -S gateway -B gateway/build -DCMAKE_BUILD_TYPE=Debug
cmake --build gateway/build -j2
ctest --test-dir gateway/build --output-on-failure
python gateway/tools/init_database.py --db gateway/lab.sqlite
```

Terminal 1 (authorizer, from `student/`, with the virtual environment active):

```sh
python simulator/server.py --host 127.0.0.1 --port 8583 --spec simulator/specs/nibss-v1.16.json --rules simulator/rules/nibss-rules.json --framing binary-2 --timeout 300
```

Terminal 2 (gateway, from `student/`):

```sh
ISO8583_DB_PATH="$PWD/gateway/lab.sqlite" ISO8583_UPSTREAM_TIMEOUT_MS=30000 gateway/build/gateway 127.0.0.1:8584 127.0.0.1:8583
```

Terminal 3 (client, with the virtual environment active):

```sh
python simulator/client.py --host 127.0.0.1 --port 8583 --spec simulator/specs/nibss-v1.16.json --rules simulator/client-rules/network-sign-on.json --framing binary-2 --timeout 40
python simulator/client.py --host 127.0.0.1 --port 8584 --spec simulator/specs/nibss-v1.16.json --rules simulator/client-rules/network-sign-on.json --framing binary-2 --timeout 40
```

The first command provides the direct baseline. Use the second to reproduce the incident. For final validation, restore the normal upstream timeout by omitting the override. Do not change the simulator to repair the gateway.

Public checks: `python tests/test_public.py gateway/build/gateway` runs the direct and gateway-mediated network management paths against the supplied simulator. The mediated check is expected to fail before repair. Parser tests are independent of the incident. Submit the corrected gateway archive and `REPORT.md` according to the worksheet.
