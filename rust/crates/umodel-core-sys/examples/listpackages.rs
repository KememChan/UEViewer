use std::time::Instant;
use umodel_core_sys::Session;

fn main() {
    let root = std::env::var("UMODEL_GAME_PATH").unwrap_or_else(|_| {
        r"C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content".to_string()
    });
    let session = Session::new().expect("session");
    session.set_game_override(16777634);
    let started = Instant::now();
    assert!(
        session.set_root(&root),
        "set_root failed: {}",
        session.last_error()
    );
    println!("root scan: {:?}", started.elapsed());
    for pattern in ["R2T1Lili", "", "*"] {
        let started = Instant::now();
        let list = session.find_packages(pattern);
        let elapsed = started.elapsed();
        println!(
            "pattern={pattern:?} count={} time={:?}",
            list.names.len(),
            elapsed
        );
        for index in [0usize, 1, 499, 500, list.names.len().saturating_sub(1)] {
            if let (Some(name), Some(path)) = (list.names.get(index), list.paths.get(index)) {
                println!("  [{index}] {name}  {path}");
            }
        }
    }
    // Print a sample of character mesh candidates (not materials/textures).
    println!("character candidates:");
    let all = session.find_packages("");
    let mut shown = 0;
    for (name, path) in all.names.iter().zip(all.paths.iter()) {
        if path.contains("/Character/Role/")
            && name.starts_with("R2T")
            && !name.starts_with("MI_")
            && !name.starts_with("T_")
            && !name.starts_with("M_")
            && !name.starts_with("SM_")
            && !name.starts_with("SK_")
            && !name.starts_with("DA_")
            && !name.starts_with("DT_")
        {
            println!("  {name}  {path}");
            shown += 1;
            if shown >= 60 {
                break;
            }
        }
    }
}
