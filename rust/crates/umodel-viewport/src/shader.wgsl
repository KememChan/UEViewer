struct Uniforms {
    view_proj: mat4x4<f32>,
    model: mat4x4<f32>,
    bones: array<mat4x4<f32>, 512>,
};

@group(0) @binding(0)
var<uniform> uniforms: Uniforms;

@group(0) @binding(1)
var base_texture: texture_2d<f32>;

@group(0) @binding(2)
var base_sampler: sampler;

struct VertexInput {
    @location(0) position: vec3<f32>,
    @location(1) normal: vec3<f32>,
    @location(2) uv: vec2<f32>,
    @location(3) bone_indices_0: vec4<u32>,
    @location(4) bone_indices_1: vec4<u32>,
    @location(5) bone_weights_0: vec4<f32>,
    @location(6) bone_weights_1: vec4<f32>,
};

struct VertexOutput {
    @builtin(position) clip_position: vec4<f32>,
    @location(0) normal: vec3<f32>,
    @location(1) uv: vec2<f32>,
};

@vertex
fn vs_main(in: VertexInput) -> VertexOutput {
    var out: VertexOutput;

    let bone_indices = array<u32, 8>(
        in.bone_indices_0.x, in.bone_indices_0.y, in.bone_indices_0.z, in.bone_indices_0.w,
        in.bone_indices_1.x, in.bone_indices_1.y, in.bone_indices_1.z, in.bone_indices_1.w,
    );
    let bone_weights = array<f32, 8>(
        in.bone_weights_0.x, in.bone_weights_0.y, in.bone_weights_0.z, in.bone_weights_0.w,
        in.bone_weights_1.x, in.bone_weights_1.y, in.bone_weights_1.z, in.bone_weights_1.w,
    );

    var skinned_position = vec4<f32>(0.0, 0.0, 0.0, 0.0);
    var skinned_normal = vec3<f32>(0.0, 0.0, 0.0);
    var total_weight = 0.0;
    for (var i = 0; i < 8; i++) {
        let weight = bone_weights[i];
        if (weight <= 0.0) {
            continue;
        }
        let bone = uniforms.bones[bone_indices[i]];
        let rotated_normal = mat3x3<f32>(
            bone[0].xyz,
            bone[1].xyz,
            bone[2].xyz
        ) * in.normal;
        skinned_position += weight * (bone * vec4<f32>(in.position, 1.0));
        skinned_normal += weight * rotated_normal;
        total_weight += weight;
    }
    if (total_weight <= 0.00001) {
        skinned_position = vec4<f32>(in.position, 1.0);
        skinned_normal = in.normal;
    } else {
        skinned_position = skinned_position / total_weight;
        skinned_normal = normalize(skinned_normal);
    }

    let world = uniforms.model * skinned_position;
    out.clip_position = uniforms.view_proj * world;
    out.normal = normalize((uniforms.model * vec4<f32>(skinned_normal, 0.0)).xyz);
    out.uv = in.uv;
    return out;
}

@fragment
fn fs_wire(in: VertexOutput) -> @location(0) vec4<f32> {
    return vec4<f32>(0.88, 0.62, 0.32, 0.85);
}

@fragment
fn fs_main(in: VertexOutput) -> @location(0) vec4<f32> {
    let n = normalize(in.normal);
    let light = normalize(vec3<f32>(0.35, -0.55, 0.9));
    let diffuse = max(dot(n, light), 0.0);
    let rim = pow(1.0 - abs(n.z), 2.0) * 0.08;
    let albedo = textureSample(base_texture, base_sampler, in.uv).rgb;
    let color = albedo * (0.34 + diffuse * 0.78) + vec3<f32>(rim);
    return vec4<f32>(color, 1.0);
}

struct LineInput {
    @location(0) position: vec3<f32>,
    @location(1) color: vec3<f32>,
};

struct LineOutput {
    @builtin(position) clip_position: vec4<f32>,
    @location(0) color: vec3<f32>,
};

@vertex
fn vs_line(in: LineInput) -> LineOutput {
    var out: LineOutput;
    out.clip_position = uniforms.view_proj * uniforms.model * vec4<f32>(in.position, 1.0);
    out.color = in.color;
    return out;
}

@fragment
fn fs_line(in: LineOutput) -> @location(0) vec4<f32> {
    return vec4<f32>(in.color, 1.0);
}
