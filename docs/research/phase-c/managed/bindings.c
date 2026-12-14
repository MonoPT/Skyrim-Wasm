__attribute__((import_module("probe_v1"), import_name("sum_range")))
extern int host_sum(int first, int count);

int sum_range(int first, int count) {
    return host_sum(first, count);
}
