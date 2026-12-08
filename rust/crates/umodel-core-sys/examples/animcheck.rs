use umodel_core_sys::Session;

#[derive(Clone, Copy)]
struct Q([f32; 4]); // x,y,z,w

impl Q {
    fn norm(v: [f32; 4]) -> Q {
        let mut q = Q(v);
        let l = (q.0[0] * q.0[0] + q.0[1] * q.0[1] + q.0[2] * q.0[2] + q.0[3] * q.0[3]).sqrt();
        if l > 1e-8 {
            for x in &mut q.0 {
                *x /= l;
            }
        } else {
            q = Q([0.0, 0.0, 0.0, 1.0]);
        }
        q
    }
    fn conj(self) -> Q {
        Q([-self.0[0], -self.0[1], -self.0[2], self.0[3]])
    }
    fn mul(self, o: Q) -> Q {
        let (ax, ay, az, aw) = (self.0[0], self.0[1], self.0[2], self.0[3]);
        let (bx, by, bz, bw) = (o.0[0], o.0[1], o.0[2], o.0[3]);
        Q([
            aw * bx + ax * bw + ay * bz - az * by,
            aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw,
            aw * bw - ax * bx - ay * by - az * bz,
        ])
    }
    fn dot(self, o: Q) -> f32 {
        self.0[0] * o.0[0] + self.0[1] * o.0[1] + self.0[2] * o.0[2] + self.0[3] * o.0[3]
    }
    fn angle(self, o: Q) -> f32 {
        let d = self.dot(o).abs().clamp(0.0, 1.0);
        2.0 * d.acos().to_degrees()
    }
}

fn main() {
    let session = Session::new().expect("session");
    let root = r"C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content";
    session.set_game_override(16777634);
    if !session.set_root(root) {
        eprintln!("root fail");
        std::process::exit(1);
    }
    if !session.load_package("R2T1LiliMd10011") {
        eprintln!("load fail");
        std::process::exit(1);
    }
    let mesh = (0..session.object_count())
        .find(|i| session.object_class(*i) == "SkeletalMesh4")
        .unwrap();
    session.load_character_animations(mesh, 0);
    let count = session.animation_count(mesh);
    let idx = (0..count)
        .find(|i| session.animation_name(mesh, *i) == "Team_Stand1")
        .or_else(|| (0..count).find(|i| session.animation_additive(mesh, *i) == 0))
        .unwrap_or(0);
    let bones = session.bones(mesh);
    println!(
        "anim='{}' bones={}",
        session.animation_name(mesh, idx),
        bones.len()
    );
    session.debug_animation_tracks(mesh, idx);
    let nonadd: Vec<(i32, String)> = (0..count)
        .filter(|i| session.animation_additive(mesh, *i) == 0)
        .map(|i| (i, session.animation_name(mesh, i)))
        .collect();
    println!("non-additive count={}", nonadd.len());
    for (i, n) in nonadd.iter().take(30) {
        println!("  nonadd[{i}] {n}");
    }
    for t in [0.0f32, 0.5] {
        let _ = t;
        let pose = session.sample_animation(mesh, idx, t);
        println!("--- t={t} ---");
        for (i, b) in bones.iter().enumerate() {
            if !(b.name == "Root"
                || b.name == "Bip001"
                || b.name == "Bip001Pelvis"
                || b.name.contains("Spine2")
                || b.name.contains("LUpperArm")
                || b.name.contains("LForearm")
                || b.name.contains("LHand")
                || b.name.contains("Head"))
            {
                continue;
            }
            let r = Q::norm(b.orientation);
            let s = Q::norm(pose[i].orientation);
            let c = s.conj();
            let rp = b.position;
            let sp = pose[i].position;
            println!(
                "{:<24} r={:5.1} conj={:5.1} r*s={:5.1} s*r={:5.1} r*conj={:5.1} conj*r={:5.1} | dpos=({:6.1},{:6.1},{:6.1})",
                b.name,
                r.angle(s),
                r.angle(c),
                r.angle(r.mul(s)),
                r.angle(s.mul(r)),
                r.angle(r.mul(c)),
                r.angle(c.mul(r)),
                sp[0] - rp[0],
                sp[1] - rp[1],
                sp[2] - rp[2]
            );
        }
    }
}
