# The network card

HTTP and HTTPS requests for the machine, done by the host. The guest asks for a URL and gets the
bytes; names (DNS), TLS, certificates, redirects and compression are the host's work (libcurl).

```
std::net -> the kernel (a request is an fd) -> registers (MMIO) -> NetworkCard -> libcurl, on its own thread
```

## The machine config

```
network = on
network_allow = repo.example.org, *.github.io
```

`network`:
- `off` (or no line): every request is `Disabled`.
- `on`: the real network.
- `folder:<path>`: no network. `http(s)://<host>/<file>` is the file `<path>/<host>/<file>`, 404 when
  it isn't there. Always the same and offline, for tests. `drun` only has this one:
  `drun machine.dvm program.drx --net <path>`.

`network_allow`: what the guest may reach, a comma separated list (`hw::NetworkPolicy`):
- `repo.example.org`: that host. `*.example.org`: every host under it, not `example.org` itself. `*`: all.
- `192.168.1.10`, `10.0.0.0/8`, `fd00::/8`: addresses.
- `localhost`: this computer.

Without the list every public address is allowed. Private addresses (this computer, the local network,
link local, ...) are refused unless the list has them *as addresses*: the address is checked when the
connection is made, so a name that leads to one doesn't help. For a server on the local network that
has a name, list both: `repo.lan, 192.168.1.10`. A request to a host that isn't allowed is `Blocked`.

Redirects (10 at most) are checked like the first URL, and never go from https to http. Certificates
are always verified. The host's proxy settings aren't used.

## In DragonOS programs

```
std::net::download("https://repo.example.org/index", "/home/index");     // its size, or an error
std::net::get("https://repo.example.org/index", text);                   // into a std::String

var fd: i32 = std::net::open("https://repo.example.org/index");          // doesn't wait
var info: std::net::Info;
std::net::wait_info(fd, info);             // waits for the response: info.status, length, type, ...
while ((n = std::fs::read(fd, buffer, 4096)) > 0) ...     // waits for bytes; 0: the end; < 0: an error
std::fs::close(fd);                        // at any time
```

`std::net::request` does the others (`Head`, `Post`) and takes headers. `get` and `download` return
`BadStatus` for an answer that isn't a 2xx; `open` and `read` give the server's page whatever its status.
The errors are `std::NetErrors`. 8 requests at once in the whole system. `user_programs/fetch` is an example.

## Registers (0x01000700 - 0x0100073F)

Big endian words, writable in supervisor mode only. SDK: `dr::NetworkRegisters`, `NetworkStatus`,
`NetworkCommands`.

| Offset | Name | | |
|---|---|---|---|
| 0x00 | ID | R | `0x4E455430` ("NET0") |
| 0x04 | Status | R | bit 0: the network is on |
| 0x08 | Command | RW | writing it runs the command |
| 0x0C | Channel | RW | the command's parameters |
| 0x10 | Address | RW | |
| 0x14 | Size | RW | |
| 0x18 | Result | R | the last command's result (< 0: an error code of libcore's) |
| 0x1C | Ready | R | bit n: channel n has a response, or failed |
| 0x20 | ChannelCount | R | 8 |

| Command | | Parameters -> result |
|---|---|---|
| 1 | Open | Address: a `std::net::Request` -> the channel |
| 2 | Info | Channel, Address: where the `std::net::Info` goes -> 0 |
| 3 | Read | Channel, Address, Size -> the bytes copied; 0: the end; `WouldBlock`: nothing there yet; an error |
| 4 | Close | Channel -> 0; an unfinished request is dropped |

- A command is finished when the write to Command is: the card never writes into the memory later. It
  only writes into RAM.
- Each channel buffers up to 256 KB; when it is full, the transfer pauses until the guest reads.
- A request that fails gives what had arrived first, then the error.
- There is no interrupt yet: the kernel looks at Ready when it schedules.
- A reset drops every request.

Downloads are checked with `std::crypto` (`crypto.md`).

## Tests

`tests/dscript/network_registers.ds` (the card, on a folder), `network_off.ds`, and `net_policy_test`
(`tests/net`: what `network_allow` lets through).
