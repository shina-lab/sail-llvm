/* Tiny C harness for the linked sail-x86 binary. Calls sail_main()
 * once and returns. Without loading a program first, sail_main
 * just performs the prelude initialisation and returns. */
#include <stdio.h>
extern void sail_main(void);
int main(void) {
  sail_main();
  return 0;
}
