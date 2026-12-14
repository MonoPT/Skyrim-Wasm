(module
    (func (export "count") (param $limit i32) (result i32)
        (local $index i32)

        loop $again
            (local.set $index (i32.add (local.get $index) (i32.const 1)))
            (br_if $again (i32.lt_u (local.get $index) (local.get $limit)))
        end

        local.get $index
    )
)
