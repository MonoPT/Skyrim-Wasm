import { read, sum_range, defer, subscribe } from "./api";

export function scalar(count: i32): i32 {
    if (count < 0 || count > 256) {
        return -1;
    }

    let total: i32 = 0;

    for (let handle = 1; handle <= count; ++handle) {
        const value = read(handle);

        if (value < 0) {
            return value;
        }

        total += value;
    }

    return total;
}

export function batch(count: i32): i32 {
    return sum_range(1, count);
}

export function begin(handle: i32): i32 {
    return defer(handle);
}

export function listen(event: i32): i32 {
    return subscribe(event);
}

export function resume(saved: i32, value: i32): i32 {
    return saved + value;
}

export function fault(): void {
    unreachable();
}
