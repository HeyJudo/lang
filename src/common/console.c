#include "epsilon/console.h"

#ifdef _WIN32
__declspec(dllimport) int __stdcall SetConsoleOutputCP(unsigned int codePage);
#endif

void epsilon_console_use_utf8(void) {
#ifdef _WIN32
    SetConsoleOutputCP(65001);
#endif
}
