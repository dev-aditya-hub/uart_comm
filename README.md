# uart_comm

Small C program for sending and receiving data over a UART on Linux using
the `termios` API. Written as a coding challenge for the RISC-V ACT
Framework enablement / M-mode firmware validation work.

## What it does

- Opens a serial device (default `/dev/ttyUSB0`)
- Configures it for 8N1 at a chosen baud rate (9600 to 921600)
- Sends a message
- Waits for a reply using `select()` with a 3 second idle timeout
- Prints whatever it received to stdout
- Reports errors with `errno` and uses distinct exit codes

## Requirements

- Linux (any distro). Not portable to native Windows.
- gcc (or clang) with a libc that provides `termios.h` and `sys/select.h`
- Access to a serial device like `/dev/ttyS0`, `/dev/ttyUSB0`, `/dev/ttyAMA0`

## Build

```
gcc -Wall -Wextra -O2 -o uart_comm uart_comm.c
```

Cross compile for RISC-V:

```
riscv64-linux-gnu-gcc -Wall -Wextra -O2 -o uart_comm uart_comm.c
```

## Run

```
./uart_comm [device] [baud] [message]
```

Defaults: `/dev/ttyUSB0`, `115200`, `"Hello UART\r\n"`.

Examples:

```
./uart_comm
./uart_comm /dev/ttyS0 9600
./uart_comm /dev/ttyUSB0 115200 "ping from host"
```

After it transmits, it listens for incoming bytes and prints them. It
exits once the line has been quiet for 3 seconds (see
`READ_TIMEOUT_SECONDS` in the source).

## Permissions

Serial devices are usually owned by the `dialout` group. If you get
`Permission denied`:

```
sudo usermod -aG dialout $USER
```

Then log out and back in (or `newgrp dialout`).

## Exit codes

```
0  success
1  bad arguments / unsupported baud
2  open() failed or device is not a TTY
3  termios configuration failed
4  write() failed
5  read() / select() failed
```

## Loopback check

With a USB-serial adapter, jumper TX to RX and run:

```
./uart_comm /dev/ttyUSB0 115200 "loopback"
```

You should see `loopback` come back in the received output.

If you do not have hardware nearby, you can also test against a pseudo
terminal pair using Python's `pty` module - useful inside WSL or a CI
job. One way:

```
python3 -c '
import os, pty, select
m, s = pty.openpty()
print(os.ttyname(s), flush=True)
while True:
    r, _, _ = select.select([m], [], [], 5)
    if not r: break
    d = os.read(m, 256)
    if not d: break
    os.write(m, b"ECHO:" + d)
' &
# note the /dev/pts/N path printed above, then:
./uart_comm /dev/pts/N 115200 "ping"
```
