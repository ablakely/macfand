#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "applesmc.h"

int main(int argc, char **argv)
{
    assert(argc == 2);
    char model[64];
    int detected = detect_apple_model(model, sizeof(model));
    if (!strcmp(argv[1], "apple")) {
        assert(detected);
        assert(!strcmp(model, "MacBookPro11,5"));
    } else {
        assert(!detected);
        assert(!model[0]);
    }
    puts("model detection PASS");
    return 0;
}
