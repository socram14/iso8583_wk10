# Part II – Incident Report: Gateway Communication Failure

## 1. Failure Reproduction

The initial tests showed that direct communication with the authorizer worked, while requests routed through the gateway failed to receive responses. Locally rejected transactions still received responses, and the gateway remained operational.

This suggested that the issue was not related to general TCP connectivity or message reception, but rather to the forwarding path between the gateway and the authorizer.

### 1.1 Direct communication

The simulator was configured to connect directly to the authorizer, bypassing the gateway.

```bash
python simulator/client.py --host 127.0.0.1 --port <AUTHORIZER_PORT> --spec simulator/specs/nibss-v1.16.json --rules simulator/client-rules/network-sign-on.json --framing binary-2 --timeout 40
```

Direct communication completed successfully.

### 1.2 Gateway-mediated communication

The same request was sent through the gateway:

```bash
python simulator/client.py --host 127.0.0.1 --port 8584 --spec simulator/specs/nibss-v1.16.json --rules simulator/client-rules/network-sign-on.json --framing binary-2 --timeout 40
```

The request failed to receive the expected authorizer response.

## 2. Diagnostic Investigation

To investigate the failure, we used `strace` to record the gateway's system calls while processing a client request.

The trace was saved to `gateway-trace.log` and inspected after sending a request through the gateway.

```bash
strace -f -tt -T -yy -s 128 -e trace=network,read,write,close,poll,ppoll,select,pselect6,epoll_wait -p 182
```

After reproducing the request, we inspected the trace:

```bash
tail -n 100 /workspace/gateway-trace.log
```

The trace showed that the gateway successfully received the client message:

```text
recvfrom(..., "\0<", 2, ...) = 2
recvfrom(..., "080022380000008000009D0000...", 60, ...) = 60
```

It also successfully connected to the authorizer on port `8583`:

```text
connect(..., 127.0.0.1:8583, ...) = -1 EINPROGRESS
getsockopt(..., SO_ERROR, [0], ...) = 0
```

However, after forwarding the request, the gateway waited for an upstream response and eventually timed out:

```text
sendto(..., "\0>080022380000008000009D0000...", 62, ...) = 62
poll(..., POLLIN, 29999) = 0 (Timeout)
```

The gateway then logged:

```text
Upstream response timed out or disconnected
```

This indicated that the TCP connection was established and the request was transmitted, but the authorizer did not return the expected response.

To locate the forwarding and framing implementation, we searched the gateway source code:

```bash
grep -RniE "send|sendto|length|payload|frame|prefix|header" gateway --include="*.cpp" --include="*.hpp" --include="*.h"
```

The search identified the relevant functions in `gateway/src/session.cpp`, including `encode_frame()` and `prepare_upstream_frame()`.

We then inspected the implementation:

```bash
sed -n '190,245p' gateway/src/session.cpp
sed -n '315,345p' gateway/src/session.cpp
```

The source inspection revealed the exact problem:

```cpp
std::string prepare_upstream_frame(const std::string& message) {
    const std::string_view body(message.data()+2,message.size()-2);
    return encode_frame(body,message.size());
}
```

The `message` variable contains the complete frame, including its two-byte length header. The `body` view excludes that header and contains only the 60-byte payload.

However, `message.size()` includes the two header bytes. Passing it to `encode_frame()` therefore caused the gateway to declare a payload length of 62 bytes instead of the actual 60 bytes.

This matched the `strace` output: the outgoing frame contained a length prefix of 62 (`"\0>"`), although only 60 payload bytes followed it. The authorizer consequently waited for additional data and eventually timed out.

This established that the problem was an incorrect payload length in the upstream frame preparation logic.

## 3. Root Cause

The root cause was an incorrect length value passed to `encode_frame()` in `prepare_upstream_frame()`.

The function correctly extracted the message body by skipping the two-byte header, but incorrectly used `message.size()` instead of `body.size()` when generating the upstream frame.

As a result, the outgoing frame advertised a payload length two bytes greater than the actual payload. The authorizer waited for the remaining bytes and did not return a response before the gateway's timeout.

This explains why direct communication worked while gateway-mediated communication failed: the incorrect length was introduced by the gateway's forwarding logic.

## 4. Correction Implemented

The correction was made in `prepare_upstream_frame()`:

```cpp
std::string prepare_upstream_frame(const std::string& message) {
    const std::string_view body(message.data()+2,message.size()-2);
    return encode_frame(body,body.size()); // Corrected line
}
```

The extracted message body is now passed to the encoder together with its actual length, ensuring that the upstream frame is constructed using the payload size.

Only the gateway was modified. The client and authorizer remained unchanged.

## 5. Validation

After recompiling and executing the corrected gateway, the simulator was run again using:

```bash
python simulator/client.py --host 127.0.0.1 --port 8584 --spec simulator/specs/nibss-v1.16.json --rules simulator/client-rules/network-sign-on.json --framing binary-2 --timeout 40
```

### 5.1 Observed result

```text
CLIENT SENT LEG 1
wire length : 60 bytes
parsed:
{
  "3": "9D0000",
  "7": "1208213332",
  "11": "800001",
  "12": "213332",
  "13": "1208",
  "41": "TERM0001",
  "t": "0800",
  "p": "2238000000800000"
}

CLIENT RECEIVED LEG 2
wire length : 56 bytes
parsed:
{
  "t": "0810",
  "p": "0238000002800000",
  "7": "1208213332",
  "11": "800001",
  "12": "213332",
  "13": "1208",
  "39": "00",
  "41": "TERM0001"
}

CLIENT RULE: default
FLOW COMPLETE after leg 2
```

### 5.2 Result interpretation

The gateway successfully forwarded the Network Sign-On request and the client received the corresponding response.

- Request MTI: `0800`
- Response MTI: `0810`
- Response code (DE39): `00`
- Terminal ID (DE41): `TERM0001`

The simulator reported `FLOW COMPLETE after leg 2`, confirming that the tested exchange completed successfully.

## 6. Conclusion

The investigation narrowed the communication failure to the gateway's upstream frame preparation logic.

The correction was implemented in `prepare_upstream_frame()` without modifying the client or authorizer.

After recompilation, the Network Sign-On test completed successfully, and the client received an approved `0810` response with DE39 equal to `00`.

This validates the corrected Network Sign-On communication path. Additional transaction and local-rejection tests are required to establish full regression coverage.