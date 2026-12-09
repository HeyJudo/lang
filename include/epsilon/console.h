/*
 * console.h - the one place that talks to the operating system's console.
 *
 * The parser and semantic reports contain symbols such as the tree lines and
 * the check mark, and the interpreter prints whatever UTF-8 text the program
 * holds. On Windows the console must be switched to UTF-8 (code page 65001)
 * for that. This is console handling, not language work, so it lives here and
 * is called once by each program's main(), not by the stages themselves.
 */
#ifndef EPSILON_CONSOLE_H
#define EPSILON_CONSOLE_H

/* Switch the console to UTF-8. Does nothing on systems that need no switch. */
void epsilon_console_use_utf8(void);

#endif
