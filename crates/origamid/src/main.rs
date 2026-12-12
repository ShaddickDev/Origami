//! origamid: Origami's background service.
//!
//! Phase 1 only detects the session (`origamid --detect`). The compositor
//! backends, system services, D-Bus interface and the module change log come
//! next; see docs/plan.md.

mod compositor;
mod host;

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    match args.first().map(String::as_str) {
        Some("--detect") => {
            let host = host::detect();
            println!("compositor={}", compositor::detect());
            println!("omarchy={}", host.omarchy);
        }
        Some("--version") => println!("origamid {}", env!("CARGO_PKG_VERSION")),
        _ => {
            eprintln!("usage: origamid --detect | --version");
            std::process::exit(2);
        }
    }
}
