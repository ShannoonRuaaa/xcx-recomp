// The rule of runtime/save_copies.h: the first argument is how many copies stay, the second the new one, then the folders there are.
// Prints the folders that go, in order.
#include <stdio.h>
#include <stdlib.h>
#include "save_copies.h"

int main(int argc, char **argv) {
    const int keep = atoi(argv[1]);
    for (;;) {
        SaveCopies s = {.fresh = argv[2]};
        for (int i = 3; i < argc; i++)
            if (argv[i]) save_copies_add(&s, argv[i]);
        const char *gone = save_copies_gone(&s, keep);
        if (!gone) return 0;
        printf("%s\n", gone);
        for (int i = 3; i < argc; i++)
            if (argv[i] == gone) argv[i] = NULL;
    }
}
