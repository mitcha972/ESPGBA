#include "console.h"
static char line[64];
static unsigned length, escape;
static int cr, invalid;
void console_reset(void) { length = escape = cr = invalid = 0; }
/* Return one event at a time. Overflow and binary input invalidate the whole
 * line, so truncating a malformed command can never turn it into an action. */
int console_feed(unsigned char c, void (*command)(const char *))
{
    if (c == '\r' || c == '\n') {
        if (c == '\n' && cr) { cr = 0; return 0; }
        cr = c == '\r';
        int reject = invalid || escape;
        line[length] = 0; length = escape = invalid = 0;
        if (!reject) command(line);
        return reject ? -1 : 1;
    }
    cr = 0;
    if (escape) {
        if (escape == 1 && c == '[') { escape = 2; return 0; }
        if (escape == 2 && (c == 'A' || c == 'B') && !length && !invalid) {
            escape = 0; command(c == 'A' ? "up" : "down"); return 1;
        }
        escape = 0; invalid = 1; return 0;
    }
    if (c == 27) { escape = 1; return 0; }
    if (c == 8 || c == 127) { if (length) length--; return 0; }
    if (c < 32 || c >= 127 || length >= sizeof(line) - 1) invalid = 1;
    else line[length++] = c;
    return 0;
}
#ifndef CONSOLE_PARSER_TEST
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include "sdkconfig.h"
#include "driver/uart_vfs.h"
#include "driver/uart.h"
void console_init(void)
{
    /* The ROM polling receiver can wedge after a hardware FIFO overrun.
     * IDF's buffered receiver handles overflow and resumes after the burst. */
    if (!uart_is_driver_installed(CONFIG_ESP_CONSOLE_UART_NUM))
        ESP_ERROR_CHECK(uart_driver_install(CONFIG_ESP_CONSOLE_UART_NUM, 1024, 0, 0, NULL, 0));
    uart_vfs_dev_use_driver(CONFIG_ESP_CONSOLE_UART_NUM);
    uart_vfs_dev_port_set_rx_line_endings(CONFIG_ESP_CONSOLE_UART_NUM, ESP_LINE_ENDINGS_LF);
    setvbuf(stdin, NULL, _IONBF, 0);
    fcntl(fileno(stdin), F_SETFL, O_NONBLOCK);
    console_reset();
}
void console_poll(void (*command)(const char *))
{
    int c;
    unsigned budget = 512;
    while (budget-- && (c = getchar()) != EOF) {
        int event = console_feed(c, command);
        if (event) {
            if (event < 0) printf("Input rejected: command too long or invalid bytes.\n");
            return;
        }
    }
    clearerr(stdin);
}
#endif
