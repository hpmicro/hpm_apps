//! Global application state: the currently opened device handle (Arc-shared
//! between the hot-plug lifecycle and commands).

use crate::device::OpenedDevice;
use std::sync::{Arc, Mutex};

pub struct AppState(pub Arc<Mutex<Option<OpenedDevice>>>);

impl AppState {
    pub fn new() -> Self {
        Self(Arc::new(Mutex::new(None)))
    }
}
