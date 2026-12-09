#pragma once
void console_init(void);
void console_reset(void);
int console_feed(unsigned char byte, void (*command)(const char *line));
void console_poll(void (*command)(const char *line));
