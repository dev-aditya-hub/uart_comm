/*
 * uart_comm.c - simple UART read/write tool for Linux using termios.
 *
 * Opens a serial device, sets it to 8N1 at the requested baud, sends a
 * message, then waits for any reply using select() with a short timeout.
 *
 * Build: gcc -Wall -Wextra -O2 -o uart_comm uart_comm.c
 * Run:   ./uart_comm /dev/ttyUSB0 115200 "hello"
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <termios.h>
#include <sys/select.h>
#include <sys/types.h>
#include <sys/stat.h>

#define READ_TIMEOUT_SECONDS 3

/* map a plain integer baud rate to the termios speed_t constant */
static speed_t baud_to_speed(long baud)
{
    switch (baud) {
        case 9600:   return B9600;
        case 19200:  return B19200;
        case 38400:  return B38400;
        case 57600:  return B57600;
        case 115200: return B115200;
        case 230400: return B230400;
        case 460800: return B460800;
        case 921600: return B921600;
        default:     return B0;
    }
}

/* set the port to 8N1, raw mode, no flow control, at the given speed */
static int configure_uart(int fd, speed_t speed)
{
    struct termios tty;

    if (tcgetattr(fd, &tty) != 0) {
        perror("tcgetattr");
        return -1;
    }

    if (cfsetispeed(&tty, speed) != 0 || cfsetospeed(&tty, speed) != 0) {
        perror("cfsetspeed");
        return -1;
    }

    /* raw mode: no canonical input, no echo, no signal chars, no translation */
    cfmakeraw(&tty);

    /* 8N1 + enable receiver, ignore modem control lines, no HW flow ctrl */
    tty.c_cflag &= ~PARENB;
    tty.c_cflag &= ~CSTOPB;
    tty.c_cflag &= ~CSIZE;
    tty.c_cflag |=  CS8;
    tty.c_cflag &= ~CRTSCTS;
    tty.c_cflag |=  CREAD | CLOCAL;

    /* let read() return immediately; we handle timing via select() */
    tty.c_cc[VMIN]  = 0;
    tty.c_cc[VTIME] = 0;

    if (tcsetattr(fd, TCSAFLUSH, &tty) != 0) {
        perror("tcsetattr");
        return -1;
    }
    return 0;
}

/* write the whole buffer, retrying on short writes / EINTR */
static int write_all(int fd, const char *buf, size_t len)
{
    size_t written = 0;
    while (written < len) {
        ssize_t n = write(fd, buf + written, len - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            perror("write");
            return -1;
        }
        written += (size_t)n;
    }
    if (tcdrain(fd) != 0) {
        perror("tcdrain");
    }
    return 0;
}

/* read until the line stays quiet for READ_TIMEOUT_SECONDS, print to stdout */
static int read_with_timeout(int fd)
{
    unsigned char buf[256];
    size_t total = 0;

    printf("Listening for UART data (timeout %d s of silence)...\n",
           READ_TIMEOUT_SECONDS);

    for (;;) {
        fd_set rfds;
        struct timeval tv;

        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        tv.tv_sec  = READ_TIMEOUT_SECONDS;
        tv.tv_usec = 0;

        int rv = select(fd + 1, &rfds, NULL, NULL, &tv);
        if (rv < 0) {
            if (errno == EINTR) continue;
            perror("select");
            return -1;
        }
        if (rv == 0) {
            break; /* timeout, no more data */
        }

        ssize_t n = read(fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR) continue;
            perror("read");
            return -1;
        }
        if (n == 0) {
            fprintf(stderr, "Device closed unexpectedly (EOF).\n");
            break;
        }

        fwrite(buf, 1, (size_t)n, stdout);
        fflush(stdout);
        total += (size_t)n;
    }

    printf("\n--- received %zu byte(s) total ---\n", total);
    return 0;
}

static void usage(const char *prog)
{
    fprintf(stderr,
        "Usage: %s [device] [baud] [message]\n"
        "  device  : serial device path (default /dev/ttyUSB0)\n"
        "  baud    : 9600, 19200, 38400, 57600, 115200,\n"
        "            230400, 460800, 921600 (default 115200)\n"
        "  message : text to transmit (default \"Hello UART\\r\\n\")\n",
        prog);
}

int main(int argc, char **argv)
{
    const char *device  = (argc > 1) ? argv[1] : "/dev/ttyUSB0";
    long        baud    = (argc > 2) ? strtol(argv[2], NULL, 10) : 115200;
    const char *message = (argc > 3) ? argv[3] : "Hello UART\r\n";

    if (argc > 1 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0)) {
        usage(argv[0]);
        return 1;
    }

    speed_t speed = baud_to_speed(baud);
    if (speed == B0) {
        fprintf(stderr, "Unsupported baud rate: %ld\n", baud);
        usage(argv[0]);
        return 1;
    }

    /* O_NONBLOCK so open() doesn't hang waiting for DCD on some adapters */
    int fd = open(device, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        fprintf(stderr, "open(%s): %s\n", device, strerror(errno));
        if (errno == EACCES) {
            fprintf(stderr,
                "Hint: add your user to the 'dialout' group:\n"
                "    sudo usermod -aG dialout $USER\n"
                "then log out and back in.\n");
        }
        return 2;
    }

    if (!isatty(fd)) {
        fprintf(stderr, "%s is not a TTY device.\n", device);
        close(fd);
        return 2;
    }

    if (configure_uart(fd, speed) != 0) {
        close(fd);
        return 3;
    }

    printf("Opened %s @ %ld baud (8N1).\n", device, baud);
    printf("Transmitting %zu byte(s): \"%s\"\n", strlen(message), message);

    if (write_all(fd, message, strlen(message)) != 0) {
        close(fd);
        return 4;
    }

    if (read_with_timeout(fd) != 0) {
        close(fd);
        return 5;
    }

    close(fd);
    return 0;
}
