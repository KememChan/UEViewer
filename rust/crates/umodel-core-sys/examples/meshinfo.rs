use umodel_core_sys::Session;

fn main() {
    let session = Session::new().expect("session");
    let root = r"C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content";
    session.set_game_override(16777634);
    if !session.set_root(root) {
        eprintln!("root fail");
        std::process::exit(1);
    }
    let pkg = std::env::args()
        .nth(1)
        .unwrap_or_else(|| "R2T1LiliMd10011".to_string());
    if !session.load_package(&pkg) {
        eprintln!("load fail");
        std::process::exit(1);
    }
    for i in 0..session.object_count() {
        if !session.object_class(i).contains("Mesh") {
            continue;
        }
        let Some(mesh) = session.mesh_data(i, 0) else {
            continue;
        };
        let mut hist = [0usize; 9];
        for w in &mesh.bone_weights {
            let n = w.iter().filter(|x| **x > 0.0001).count();
            hist[n.min(8)] += 1;
        }
        println!(
            "mesh {} verts={} influence histogram (nonzero weights per vertex) = {:?}",
            session.object_name(i),
            mesh.positions.len(),
            &hist[..]
        );
        println!("  sample weights: {:?}", &mesh.bone_weights[0]);
        println!("  sample indices: {:?}", &mesh.bone_indices[0]);
        break;
    }
}
