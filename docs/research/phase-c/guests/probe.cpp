#include "api.h"

extern "C" int scalar(int count) {
    if (count < 0 || count > 256) {
        return -1;
    }

    int total = 0;

    for (int handle = 1; handle <= count; ++handle) {
        int value = read(handle);

        if (value < 0) {
            return value;
        }

        total += value;
    }

    return total;
}

extern "C" int batch(int count) {
    return sum_range(1, count);
}

extern "C" int begin(int handle) {
    return defer(handle);
}

extern "C" int listen(int event) {
    return subscribe(event);
}

extern "C" int resume(int saved, int value) {
    return saved + value;
}

extern "C" void fault() {
    __builtin_trap();
}
