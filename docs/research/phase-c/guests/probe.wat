(module
    (import "probe_v1" "read" (func $read (param i32) (result i32)))
    (import "probe_v1" "sum_range" (func $sum (param i32 i32) (result i32)))
    (import "probe_v1" "defer" (func $defer (param i32) (result i32)))
    (import "probe_v1" "subscribe" (func $subscribe (param i32) (result i32)))

    (func (export "scalar") (param $count i32) (result i32)
        (local $index i32)
        (local $value i32)
        (local $total i32)

        (if (i32.gt_u (local.get $count) (i32.const 256))
            (then (return (i32.const -1)))
        )

        block $done
            loop $again
                (br_if $done (i32.eq (local.get $index) (local.get $count)))

                (local.set $index (i32.add (local.get $index) (i32.const 1)))
                (local.set $value (call $read (local.get $index)))

                (if (i32.lt_s (local.get $value) (i32.const 0))
                    (then (return (local.get $value)))
                )

                (local.set $total (i32.add (local.get $total) (local.get $value)))
                br $again
            end
        end

        local.get $total
    )

    (func (export "batch") (param i32) (result i32)
        (call $sum (i32.const 1) (local.get 0))
    )

    (func (export "begin") (param i32) (result i32)
        (call $defer (local.get 0))
    )

    (func (export "listen") (param i32) (result i32)
        (call $subscribe (local.get 0))
    )

    (func (export "resume") (param i32 i32) (result i32)
        (i32.add (local.get 0) (local.get 1))
    )

    (func (export "fault")
        unreachable
    )
)
