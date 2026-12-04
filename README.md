# ISO 8583 - Week 10 Day 4 - Student starter

This is the **complete Day 3 TCP gateway and 57-DE NIBSS parser**, extended with an
**unfinished Day 4 SQLite RAII wrapper**. You must implement the wrapper and use it
to persist financial operations. The TCP gateway remains a transparent proxy;
it must not fabricate responses, apply merchant authorization rules, or change
forwarded data. See `../worksheet/DAY04_START_HERE.md` and the PDF worksheet
in that same directory.

## What's provided

- Fully working `gateway`, `session`, `logger`, `iso8583_parser` modules
- `include/database.hpp`, `src/database.cpp` with method bodies marked TODO
- `schema.sql` plus `tools/init_database.py` to provision a test database
- Public TCP and persistence acceptance suites
- Worksheet with general SQL questions and an SQLite C API quick reference

## Start

```sh
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build -j2
ctest --test-dir build --output-on-failure
python3 tools/init_database.py --db /tmp/day04.sqlite --reset
ISO8583_DB_PATH=/tmp/day04.sqlite ./build/gateway 127.0.0.1:8500 127.0.0.1:8501
```

Run the existing gateway regression:

```sh
python3 tests/test_gateway_integration.py --gateway ./build/gateway
```

Run the **Day 4** acceptance suite once you have implemented persistence:

```sh
python3 tests/public/test_persistence.py --gateway ./build/gateway
```

**Expected starter condition:** build and Day 3 tests pass; the Day 4 tests **fail**
until the SQLite wrapper and gateway persistence integration are implemented.

## Operating constraints

Each worker must use a separate SQLite connection to the same database file
selected via `ISO8583_DB_PATH`. Keep binding placeholders named (`:stan`, `:rrn`,
`:day`); positional bind arguments must use per-statement constants, not magic
numeric literals. Use the schema and correlation contract specified in the PDF.

All testing uses synthetic data. Never persist raw ISO messages or full PAN,
Track 2, PIN blocks or DE55 contents.


## SQL and relational database questions 

**Question 1**  
What is SQL injection? Explain the difference between the SQL statement and its bound parameter values, and why parameterized queries protect against this vulnerability.

**Answer:**  
SQL injection happens when someone inserts malicious SQL into a query from a provided input. Parameterized queries prevent this by keeping the SQL statement separate from its values, so user input is treated as data and cannot change the query.

**Question 2**  
Explain the purpose of a primary key and a foreign key in a relational database. Give an example of how each could be used in a transaction-processing system.

**Answer:**  
A primary key uniquely identifies each record, like the id in a transactions table. A foreign key connects records between tables, so it is a primary key from another table, an example is a customer_id that references a customer from the customers table into purchases_table.

**Question 3**  
A transaction requires two related database updates, but the second one fails. Explain atomicity and how COMMIT and ROLLBACK preserve a consistent result.

**Answer:**  
Atomicity means all database operations succeed together or none are saved. COMMIT saves the changes, while ROLLBACK cancels them if something fails. This prevents incomplete updates.

**Question 4**  
Two database clients read the same record and both attempt to update it. What is a lost update? Explain one database-level method of preventing it.

**Answer:**  
A lost update happens when one client's changes are overwritten by another client's update. It can be prevented with transactions and appropriate locking or isolation, so conflicting updates do not overwrite each other.

**Question 5**  
A database contains millions of transaction records. Explain how an index can speed up searches by a transaction reference and date, and identify one cost of maintaining indexes.

**Answer:**  
An index helps the database find records faster without checking every row. For example, an index on stan, rrn, and transaction_date speeds up transaction searches. The downside is that indexes use extra storage and make inserts and updates slightly slower.