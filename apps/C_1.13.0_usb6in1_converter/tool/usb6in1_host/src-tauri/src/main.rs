#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

fn main() {
    usb6in1_host_lib::run()
}
