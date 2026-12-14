import assert from "node:assert/strict";
import { readFileSync } from "node:fs";

function read(handle) {
    if (handle < 1 || handle > 256) {
        return -1;
    }

    return handle;
}

function sumRange(first, count) {
    if (first !== 1 || count < 0 || count > 256) {
        return -1;
    }

    let total = 0;

    for (let handle = 1; handle <= count; handle += 1) {
        total += read(handle);
    }

    return total;
}

function unexpected() {
    throw new Error("Unexpected callback");
}

const bytes = readFileSync(process.argv[2]);
const module = new WebAssembly.Module(bytes);

const instance = new WebAssembly.Instance(module, {
    probe_v1: {
        read,
        sum_range: sumRange,
        defer: unexpected,
        subscribe: unexpected,
    },
});

for (let count = -1; count <= 257; count += 1) {
    const expected = count >= 0 && count <= 256 ? count * (count + 1) / 2 : -1;

    assert.equal(instance.exports.scalar(count), expected);
    assert.equal(instance.exports.batch(count), expected);
}

assert.throws(() => instance.exports.fault(), WebAssembly.RuntimeError);

console.log("V8 reads and trap passed.");
