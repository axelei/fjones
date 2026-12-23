#ifndef FJ_TEST_MAIN_H
#define FJ_TEST_MAIN_H

#include <stdbool.h>

/* The command line's side of the tests and the benchmark (docs/TESTING.md): main() gives it the
   options it doesn't know itself, and once the game is up lets it run what was asked for. */

/* argv[i] may be a test's option: notes it. */
void test_option(int argc, char *argv[], int i);
/* A console's test build has no command line: what it is to do instead. Nothing in other builds. */
void test_console_build(void);
/* A test or the benchmark was asked for. */
bool test_wanted(void);
/* Runs it: its exit code, or -1 if none was asked for. */
int test_run(int skill);

#endif
