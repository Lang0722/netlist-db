//! [`Identity`]: which definition (subckt, function, model, ...) a key stands
//! for, while the definitions are borrowed.

use core::ptr;

/// The identity of a value that stays in place for as long as a walk or an
/// evaluation keeps it borrowed: its address. Two identities are equal when they
/// are of the same value, not of two equal ones. An identity is only compared
/// with those made while the same values are borrowed, so that no address is
/// reused for another value meanwhile. It is a key, not a reference: it gives no
/// access to the value.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub(crate) struct Identity(usize);

impl Identity {
    /// The identity of `value`
    #[inline]
    pub(crate) fn of<T>(value: &T) -> Self {
        Self(ptr::from_ref(value) as usize)
    }
}
