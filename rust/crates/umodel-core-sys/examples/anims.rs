use std::time::Instant;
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
    let mesh = (0..session.object_count())
        .find(|i| session.object_class(*i) == "SkeletalMesh4")
        .expect("mesh");
    println!("mesh object {mesh}: {}", session.object_name(mesh));
    let t0 = Instant::now();
    let loaded = session.load_character_animations(mesh, 0);
    println!(
        "loaded {} animation packages in {:.2}s",
        loaded,
        t0.elapsed().as_secs_f32()
    );
    let count = session.animation_count(mesh);
    println!(
        "sequences: {count}, bones: {}",
        session.animation_bone_count(mesh)
    );
    for i in 0..count.min(12) {
        println!(
            "  anim[{i}] '{}' frames={} rate={:.1}",
            session.animation_name(mesh, i),
            session.animation_frame_count(mesh, i),
            session.animation_rate(mesh, i)
        );
    }
    if count > 0 {
        let target = (0..count)
            .find(|i| session.animation_name(mesh, *i).contains("Attack01"))
            .unwrap_or(0);
        let frames = session.animation_frame_count(mesh, target);
        let rate = session.animation_rate(mesh, target);
        let dur = frames as f32 / rate.max(1.0);
        println!(
            "  checking '{}' frames={frames} rate={rate} dur={dur:.2}s",
            session.animation_name(mesh, target)
        );
        let a = session.sample_animation(mesh, target, 0.0);
        let b = session.sample_animation(mesh, target, dur * 0.4);
        let mut changed = 0;
        let mut maxd = 0.0f32;
        for (pa, pb) in a.iter().zip(b.iter()) {
            let d = (pa.orientation[0] - pb.orientation[0]).abs()
                + (pa.orientation[1] - pb.orientation[1]).abs()
                + (pa.orientation[2] - pb.orientation[2]).abs()
                + (pa.orientation[3] - pb.orientation[3]).abs();
            if d > 1e-4 {
                changed += 1;
            }
            if d > maxd {
                maxd = d;
            }
        }
        println!(
            "  bones changed between t=0 and t={:.2}s: {} / {} (max quat delta {:.4})",
            dur * 0.4,
            changed,
            a.len(),
            maxd
        );

        let mut type_hist = [0usize; 4];
        let mut non_additive = Vec::new();
        for i in 0..count {
            let add = session.animation_additive(mesh, i) as usize;
            type_hist[add.min(3)] += 1;
            if add == 0 {
                non_additive.push(session.animation_name(mesh, i));
            }
        }
        println!(
            "  additive type histogram [none,local,rot]: {:?}",
            &type_hist[..3]
        );
        println!(
            "  non-additive count={} sample={:?}",
            non_additive.len(),
            &non_additive[..non_additive.len().min(10)]
        );

        let ref_bones = session.bones(mesh);
        {
            let idx = (0..count)
                .find(|i| session.animation_name(mesh, *i).contains("Attack01"))
                .unwrap_or(0);
            let dur = session.animation_frame_count(mesh, idx) as f32
                / session.animation_rate(mesh, idx).max(1.0);
            let mut bad = 0usize;
            for step in 0..20 {
                let t = dur * step as f32 / 20.0;
                let pose = session.sample_animation(mesh, idx, t);
                for p in &pose {
                    if !p.position.iter().all(|v| v.is_finite())
                        || !p.orientation.iter().all(|v| v.is_finite())
                    {
                        bad += 1;
                    }
                }
            }
            println!("  non-finite bone values across 20 samples: {bad}");
        }
        for name in ["Attack01", "Motor_Burning_L", "Stand", "Idle", "Move"] {
            let Some(idx) = (0..count).find(|i| session.animation_name(mesh, *i).contains(name))
            else {
                continue;
            };
            let add = session.animation_additive(mesh, idx);
            let pose = session.sample_animation(mesh, idx, 0.0);
            let mut worst = 0.0f32;
            let mut worst_bone = String::new();
            for (i, p) in pose.iter().enumerate() {
                if let Some(r) = ref_bones.get(i) {
                    let dx = p.position[0] - r.position[0];
                    let dy = p.position[1] - r.position[1];
                    let dz = p.position[2] - r.position[2];
                    let d = (dx * dx + dy * dy + dz * dz).sqrt();
                    if d > worst {
                        worst = d;
                        worst_bone = r.name.clone();
                    }
                }
            }
            println!(
                "  '{name}' additiveType={add} frames={} max local pos delta vs ref={:.3} at {}",
                session.animation_frame_count(mesh, idx),
                worst,
                worst_bone
            );
            if name == "Attack01" {
                let p = session.sample_animation(mesh, idx, 0.0);
                for b in [1usize, 20, 60, 120, 200] {
                    if let (Some(r), Some(s)) = (ref_bones.get(b), p.get(b)) {
                        println!(
                            "    bone {b} {} ref_rot={:?} sample_rot={:?} ref_pos={:?} sample_pos={:?}",
                            r.name, r.orientation, s.orientation, r.position, s.position
                        );
                    }
                }
            }
        }
    }
}
