TCP Gateway – ISO 8583
1. How to Run the Program

From the project root directory, execute:

To compile:

bash
g++ src/gateway.cpp -o bin/gateway


To test:

bash
python3 tests/test_gateway.py --gateway-cmd './bin/gateway {listen} {authorizer}'


To execute:

bash
./bin/gateway <listen_ip:port> <authorizer_ip:port>


Example:

bash
./bin/gateway 127.0.0.1:5000 127.0.0.1:6000


In this example, the gateway listens for client connections on 127.0.0.1:5000 and forwards their data to the authorizer at 127.0.0.1:6000.

2. Connection Ownership and Concurrency

The gateway uses a multithreaded architecture. The main thread owns the listening socket and continuously accepts incoming client connections.

Whenever a client connects, the gateway creates a dedicated worker thread to handle that session.

Each worker thread owns two connected sockets:

One accepted socket for communication with its client.
One outgoing socket dedicated to that client's authorizer connection.

The worker uses poll() to monitor both sockets and forwards received bytes in both directions without modifying them.

The forwarding loop remains active until the session ends or an error occurs. The send_all() function handles partial writes by repeatedly calling send() until all bytes have been forwarded or an error occurs.

Since each client session has its own worker thread and authorizer socket, multiple clients can communicate concurrently. An error in one session terminates only that session and does not intentionally affect other active connections.

3. Questions and Answers<br>
1- Why can one recv() return only part of an ISO 8583 message?
    TCP is a byte-stream protocol, not a message-oriented protocol. It does not preserve application-level message boundaries.
    When recv() is called, it returns the bytes currently available in the socket buffer, up to the requested amount.
    Therefore, an ISO 8583 message may arrive in several separate reads, or multiple messages may arrive in a single read. The application must not assume that one recv() corresponds to one complete ISO 8583 message.

2- What is the difference between the listening socket and an accepted socket?
    The listening socket waits for incoming connection requests. It is created using socket(), associated with an IP address and port using bind(), and placed into listening mode using listen().
    When a client connects, accept() returns a new socket dedicated to communication with that specific client.
    The listening socket continues accepting new connections, while the accepted socket handles data exchange with an individual client.

3- Why does a successful send() not always mean that all requested bytes were sent?
    The send() function may transmit fewer bytes than requested because of socket buffer limitations or operating system constraints. A successful call indicates how many bytes were accepted for sending, not necessarily that the entire requested buffer was transmitted.
    For this reason, the gateway implements send_all(), which repeatedly calls send() until all bytes have been accepted or an error occurs.

4- How can the gateway serve several long-lived client connections concurrently?
    The gateway uses a multithreaded architecture.The main thread continuously accepts incoming connections and creates a separate worker thread for each client.
    Each worker independently manages its client's socket and its dedicated authorizer socket. This allows multiple client sessions to remain active simultaneously.
    Within each worker, poll() monitors both sockets so that data can be forwarded in either direction without closing the connection after an individual message.

5- When one authorizer connection fails, what should happen to the other active clients?
    Only the session associated with the failed authorizer connection should terminate.Its worker thread detects the error, closes both connected sockets, and releases the session resources.Other worker threads continue operating independently, allowing their client sessions to remain active without interruption.
    This isolation prevents an error in one session from crashing the gateway or disconnecting unrelated clients.

4. Public Test Results

The following table summarizes the public tests executed using the Python test script located in the tests/test_gateway.py directory.
Test execution summary:
----------------------------------------------------------------------
Test	Result
P1: A request and response through the gateway	... ok<br>
P2: Multiple messages on one connection	... ok<br>
P3: Two concurrent clients	... ok<br>
P4: Disconnect and reconnect	... ok<br>
P5: Binary byte preservation	... ok<br>


Ran 5 tests in 1.284s

OK