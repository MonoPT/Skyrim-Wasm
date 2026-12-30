//! The first supported body takes one Int, writes a temporary and returns it.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum IntBody {
    AddConstant(i32),
}
