# The crypto device

SHA-256 and Ed25519 signature checks, done by the host (OpenSSL's libcrypto). Always there: no setting
in the machine config, the same results everywhere. It only checks signatures, so it never has a
private key; signing is done outside the machine.

## In DragonOS programs

```
var digest: std::crypto::Digest;
std::crypto::sha256_file("/home/index", digest);         // 0, or an error
std::crypto::sha256(text, digest);

var hash: std::crypto::Sha256;                           // piece by piece, e.g. while downloading
while ((n = std::fs::read(fd, buffer, 4096)) > 0)
    hash.update(buffer, n);
r = hash.finish(digest);                                 // also gives an update's error

var key: std::crypto::PublicKey;                         // all three: from_hex, to_hex
var signature: std::crypto::Signature;
if (std::crypto::verify(key, signature, data, size) == std::Ok) ...
```

Only `std::Ok` from `verify` means the signature is good: check for that, not for `BadSignature`.

A signature from the host, with OpenSSL:

```
openssl genpkey -algorithm ed25519 -out key.pem
openssl pkey -in key.pem -pubout -outform DER | tail -c 32 | xxd -p -c 99       # the public key
openssl pkeyutl -sign -rawin -inkey key.pem -in index -out index.sig            # 64 bytes
```

## Registers (0x01000740 - 0x0100075F)

Big endian words, writable in supervisor mode only. SDK: `dr::CryptoRegisters`, `CryptoCommands`.

| Offset | Name | | |
|---|---|---|---|
| 0x00 | ID | R | `0x43525930` ("CRY0") |
| 0x04 | Command | RW | writing it runs the command |
| 0x08 | Context | RW | the command's parameters |
| 0x0C | Address | RW | |
| 0x10 | Size | RW | |
| 0x14 | Result | R | the last command's result (< 0: an error code of libcore's) |
| 0x18 | ContextCount | R | 16 |

| Command | | Parameters -> result |
|---|---|---|
| 1 | HashOpen | Size: the algorithm (1: SHA-256) -> a context |
| 2 | HashUpdate | Context, Address, Size -> the bytes taken (1 MiB at most: call it again for the rest) |
| 3 | HashFinish | Context, Address: where the 32 bytes go -> 32. Again: the same digest; HashUpdate: `InvalidArgument` |
| 4 | HashClose | Context -> 0 |
| 5 | Verify | Address: a `std::crypto::VerifyRequest` -> 0, `BadSignature`, `BadKey`, ... (4 MiB of data at most) |

A command is finished when the write to Command is. A reset drops every hash.

Tests: `tests/dscript/crypto_registers.ds` (the published FIPS 180 and RFC 8032 vectors).
