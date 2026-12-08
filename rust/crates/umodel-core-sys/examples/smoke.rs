use umodel_core_sys::Session;

fn main() {
    println!("umodel core version: {}", Session::version());
    let session = Session::new().expect("session");
    let root = std::env::args().nth(1).unwrap_or_else(|| {
        r"C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content".to_string()
    });
    // Wuthering Waves (GAME_UE4(26)+2)
    session.set_game_override(16777634);
    println!("setting root: {root}");
    if !session.set_root(&root) {
        eprintln!("set_root failed: {}", session.last_error());
        std::process::exit(1);
    }
    println!("root ok");
    let package = std::env::args()
        .nth(2)
        .unwrap_or_else(|| "R2T1LiliMd10011".to_string());
    println!("loading package: {package}");
    if !session.load_package(&package) {
        eprintln!("load_package failed: {}", session.last_error());
        std::process::exit(1);
    }
    let count = session.object_count();
    println!("objects: {count}");
    for i in 0..count.min(20) {
        println!(
            "  [{i}] {} ({}) - {}",
            session.object_name(i),
            session.object_class(i),
            session.object_package(i)
        );
    }
    for i in 0..count {
        if session.object_class(i).contains("Mesh") {
            println!(
                "mesh object [{i}] {} ({})",
                session.object_name(i),
                session.object_class(i)
            );
            match session.mesh_data(i, 0) {
                Some(mesh) => {
                    println!(
                        "  vertices={} indices={} bounds={:?}..{:?}",
                        mesh.positions.len(),
                        mesh.indices.len(),
                        mesh.bounds_min,
                        mesh.bounds_max
                    );
                }
                None => println!("  no mesh data: {}", session.last_error()),
            }
            break;
        }
    }
}
