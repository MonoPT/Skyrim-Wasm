//! Single-owner execution of one-Int resumable Papyrus guests and host-callback
//! Wasmtime instances for the Skyrim SKSE plugin.
//! Hosts schedule waits. This crate never holds a VM pointer or starts a timer.
mod guest;
pub mod host;

use guest::Guest;
use sha2::{Digest, Sha256};
use std::sync::atomic::{AtomicU64, Ordering};
use wasmtime::{Config, Engine, Module};

const FRAME: usize = 1028;
const PAGE: usize = 65536;
const MAGIC: &[u8; 4] = b"SW01";
pub const SAVE_SIZE: usize = 4 + 8 + 8 + 4 + PAGE;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Failure {
    InvalidModule,
    InvalidRequest,
    Budget,
    Trap,
    Stale,
    BadSave,
    Internal,
}

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Outcome {
    Done(i32),
    Wait { ticket: u64, seconds: f32 },
}

enum Phase {
    Ready,
    Waiting { ticket: u64, seconds: f32 },
    Saved([u8; 32]),
    Closed,
}

pub struct Session {
    module: Module,
    guest: Option<Guest>,
    phase: Phase,
}

// Tickets are process-local. Never recycle one, even across cancellation or reload.
fn next_ticket() -> Result<u64, Failure> {
    static NEXT: AtomicU64 = AtomicU64::new(1);
    let mut id = NEXT.load(Ordering::Relaxed);
    loop {
        let next = id.checked_add(1).ok_or(Failure::Internal)?;
        match NEXT.compare_exchange_weak(id, next, Ordering::Relaxed, Ordering::Relaxed) {
            Ok(_) => return Ok(id),
            Err(current) => id = current,
        }
    }
}

impl Session {
    pub fn new(wasm: &[u8], fuel: u64) -> Result<Self, Failure> {
        guest::check_layout(wasm)?;
        let mut config = Config::new();
        config.consume_fuel(true);
        let engine = Engine::new(&config).map_err(|_| Failure::Internal)?;
        let module = Module::new(&engine, wasm).map_err(|_| Failure::InvalidModule)?;
        let guest = Guest::new(&module, fuel)?;
        Ok(Self {
            module,
            guest: Some(guest),
            phase: Phase::Ready,
        })
    }

    pub fn start(&mut self, input: i32) -> Result<Outcome, Failure> {
        if !matches!(self.phase, Phase::Ready) {
            return Err(Failure::Stale);
        }
        let guest = self.guest.as_mut().ok_or(Failure::Internal)?;
        guest.bytes_mut()[FRAME + 12..FRAME + 16].copy_from_slice(&input.to_le_bytes());
        self.advance()
    }

    fn check_ticket(&self, id: u64) -> Result<f32, Failure> {
        match self.phase {
            Phase::Waiting { ticket, seconds } if ticket == id => Ok(seconds),
            _ => Err(Failure::Stale),
        }
    }

    pub fn resume(&mut self, ticket: u64) -> Result<Outcome, Failure> {
        self.check_ticket(ticket)?;
        self.advance()
    }

    fn advance(&mut self) -> Result<Outcome, Failure> {
        // Consume permission before entering Wasm. A trap cannot replay a wait.
        self.phase = Phase::Closed;
        let guest = self.guest.as_mut().ok_or(Failure::Internal)?;
        match guest.run()? {
            guest::Step::Wait(seconds) => self.wait(seconds),
            guest::Step::Done(value) => {
                self.guest = None;
                Ok(Outcome::Done(value))
            }
        }
    }

    fn wait(&mut self, seconds: f32) -> Result<Outcome, Failure> {
        let ticket = next_ticket()?;
        self.phase = Phase::Waiting { ticket, seconds };
        Ok(Outcome::Wait { ticket, seconds })
    }

    pub fn cancel(&mut self, ticket: u64) -> Result<(), Failure> {
        self.check_ticket(ticket)?;
        self.phase = Phase::Closed;
        self.guest = None;
        Ok(())
    }

    /// Retire the ticket and drop the store. Only this live session can accept
    /// the saved image, once. The host owns the bytes and the scheduling clock.
    pub fn save(&mut self, ticket: u64) -> Result<Vec<u8>, Failure> {
        let seconds = self.check_ticket(ticket)?;
        let guest = self.guest.as_ref().ok_or(Failure::Internal)?;
        let mut image = Vec::with_capacity(SAVE_SIZE);
        image.extend_from_slice(MAGIC);
        image.extend_from_slice(&ticket.to_le_bytes());
        image.extend_from_slice(&guest.fuel()?.to_le_bytes());
        image.extend_from_slice(&seconds.to_le_bytes());
        image.extend_from_slice(guest.bytes());
        self.phase = Phase::Saved(Sha256::digest(&image).into());
        self.guest = None;
        Ok(image)
    }

    /// Restore the pending request without calling the guest or replenishing fuel.
    pub fn reload(&mut self, image: &[u8]) -> Result<Outcome, Failure> {
        let Phase::Saved(expected) = self.phase else {
            return Err(Failure::Stale);
        };
        if image.len() != SAVE_SIZE
            || !image.starts_with(MAGIC)
            || Sha256::digest(image).as_slice() != expected
        {
            return Err(Failure::BadSave);
        }
        let fuel = u64::from_le_bytes(image[12..20].try_into().unwrap());
        let seconds = f32::from_le_bytes(image[20..24].try_into().unwrap());
        let mut guest = Guest::new(&self.module, fuel)?;
        guest.bytes_mut().copy_from_slice(&image[24..]);
        self.guest = Some(guest);
        self.wait(seconds)
    }
}
