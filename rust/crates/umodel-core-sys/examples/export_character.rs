use umodel_core_sys::Session;

fn main() {
    let root = std::env::var("UMODEL_GAME_PATH").unwrap_or_else(|_| {
        r"C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content".to_string()
    });
    let package = std::env::args()
        .nth(1)
        .unwrap_or_else(|| "S_NH_FemaleMS_009".to_string());
    let format = std::env::args()
        .nth(2)
        .and_then(|value| value.parse::<i32>().ok())
        .unwrap_or(1);
    let directory = std::env::args()
        .nth(3)
        .unwrap_or_else(|| "exported".to_string());

    let session = Session::new().expect("session");
    session.set_game_override(16777634);
    if !session.set_root(&root) {
        eprintln!("set_root failed: {}", session.last_error());
        std::process::exit(1);
    }
    if !session.load_package(&package) {
        eprintln!("load_package failed: {}", session.last_error());
        std::process::exit(1);
    }

    let mut mesh = None;
    for index in 0..session.object_count() {
        let class = session.object_class(index);
        if class.contains("Mesh") {
            println!("mesh[{index}] {} ({class})", session.object_name(index));
            if mesh.is_none() {
                mesh = Some(index);
            }
        }
    }
    let Some(index) = mesh else {
        eprintln!("no mesh object found");
        std::process::exit(1);
    };

    let animations = session.load_character_animations(index, 0);
    println!(
        "loaded {animations} animation package(s), {} clips",
        session.animation_count(index)
    );
    let started = std::time::Instant::now();
    let exported = session.export_mesh_format(index, &directory, format);
    println!(
        "export format={format} result={exported} time={:?} error={:?}",
        started.elapsed(),
        session.last_error()
    );
    if !exported {
        std::process::exit(1);
    }
}
