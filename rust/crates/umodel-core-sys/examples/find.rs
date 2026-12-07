use umodel_core_sys::Session;

fn main() {
    let pattern = std::env::args()
        .nth(1)
        .unwrap_or_else(|| "R2T1Lili".to_string());
    let root = std::env::var("UMODEL_GAME_PATH").unwrap_or_else(|_| {
        r"C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content\Paks".to_string()
    });
    let game = std::env::var("UMODEL_GAME")
        .ok()
        .and_then(|value| value.parse::<i32>().ok())
        .unwrap_or(16777634);

    let session = Session::new().expect("core session");
    session.set_game_override(game);
    if !session.set_root(&root) {
        eprintln!("scan failed: {}", session.last_error());
        std::process::exit(1);
    }
    let list = session.find_packages(&pattern);
    for (name, path) in list.names.iter().zip(list.paths.iter()) {
        println!("{name}\t{path}");
    }
    eprintln!("{} package(s)", list.names.len());
}
