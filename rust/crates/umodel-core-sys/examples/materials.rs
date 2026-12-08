use umodel_core_sys::Session;

fn main() {
    let session = Session::new().expect("session");
    let root = std::env::var("UMODEL_GAME_PATH").unwrap_or_else(|_| {
        r"C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content".to_string()
    });
    session.set_game_override(16777634);
    if !session.set_root(&root) {
        eprintln!("set_root failed: {}", session.last_error());
        std::process::exit(1);
    }
    let pkg = std::env::args()
        .nth(1)
        .unwrap_or_else(|| "R2T1LiliMd10011".to_string());
    if !session.load_package(&pkg) {
        eprintln!("load failed: {}", session.last_error());
        std::process::exit(1);
    }
    let count = session.object_count();
    for i in 0..count {
        let class = session.object_class(i);
        if !class.contains("Mesh") {
            continue;
        }
        println!("OBJECT [{i}] {} ({})", session.object_name(i), class);
        let lods = session.mesh_lod_count(i);
        println!("  lods={lods}");
        let mats = session.materials(i, 0);
        for (mi, m) in mats.iter().enumerate() {
            println!(
                "  mat[{mi}] name='{}' class='{}' diffuse='{}'",
                m.name, m.class_name, m.diffuse_name
            );
            match session.material_texture(i, 0, mi, 0) {
                Some(t) => println!("      texture {}x{}", t.width, t.height),
                None => println!("      texture FAILED: {}", session.last_error()),
            }
        }
    }
}
