use anyhow::{Context, Result};
use bytemuck::{Pod, Zeroable};
use glam::{Mat4, Vec3};
use std::mem;
use wgpu::util::DeviceExt;

const DEPTH_FORMAT: wgpu::TextureFormat = wgpu::TextureFormat::Depth32Float;
const MAX_BONES: usize = 512;

/// Minimal display handle so wgpu permits creating a surface on Windows.
#[derive(Debug)]
struct WindowsDisplay;

impl raw_window_handle::HasDisplayHandle for WindowsDisplay {
    fn display_handle(
        &self,
    ) -> std::result::Result<raw_window_handle::DisplayHandle<'_>, raw_window_handle::HandleError>
    {
        let raw = raw_window_handle::RawDisplayHandle::Windows(
            raw_window_handle::WindowsDisplayHandle::new(),
        );
        unsafe { Ok(raw_window_handle::DisplayHandle::borrow_raw(raw)) }
    }
}

#[repr(C)]
#[derive(Clone, Copy, Pod, Zeroable)]
struct Vertex {
    position: [f32; 3],
    normal: [f32; 3],
    uv: [f32; 2],
    bone_indices: [u16; 8],
    bone_weights: [f32; 8],
}

impl Vertex {
    const ATTRS: [wgpu::VertexAttribute; 7] = wgpu::vertex_attr_array![
        0 => Float32x3,
        1 => Float32x3,
        2 => Float32x2,
        3 => Uint16x4,
        4 => Uint16x4,
        5 => Float32x4,
        6 => Float32x4
    ];

    fn layout() -> wgpu::VertexBufferLayout<'static> {
        wgpu::VertexBufferLayout {
            array_stride: mem::size_of::<Self>() as wgpu::BufferAddress,
            step_mode: wgpu::VertexStepMode::Vertex,
            attributes: &Self::ATTRS,
        }
    }
}

#[repr(C)]
#[derive(Clone, Copy, Pod, Zeroable)]
struct LineVertex {
    position: [f32; 3],
    color: [f32; 3],
}

impl LineVertex {
    const ATTRS: [wgpu::VertexAttribute; 2] =
        wgpu::vertex_attr_array![0 => Float32x3, 1 => Float32x3];

    fn layout() -> wgpu::VertexBufferLayout<'static> {
        wgpu::VertexBufferLayout {
            array_stride: mem::size_of::<Self>() as wgpu::BufferAddress,
            step_mode: wgpu::VertexStepMode::Vertex,
            attributes: &Self::ATTRS,
        }
    }
}

#[repr(C)]
#[derive(Clone, Copy, Pod, Zeroable)]
struct Uniforms {
    view_proj: [[f32; 4]; 4],
    model: [[f32; 4]; 4],
    bones: [[[f32; 4]; 4]; MAX_BONES],
}

#[derive(Clone, Copy, Debug)]
pub struct OrbitCamera {
    pub yaw: f32,
    pub pitch: f32,
    pub distance: f32,
    pub target: Vec3,
}

impl Default for OrbitCamera {
    fn default() -> Self {
        Self {
            yaw: 1.816,
            pitch: 0.16,
            distance: 2.5,
            target: Vec3::ZERO,
        }
    }
}

#[derive(Clone, Debug)]
pub struct ViewportTexture {
    pub width: u32,
    pub height: u32,
    pub rgba: Vec<u8>,
}

#[derive(Clone, Debug)]
pub struct ViewportSection {
    pub first_index: u32,
    pub index_count: u32,
    pub texture: Option<ViewportTexture>,
}

struct DrawSection {
    first_index: u32,
    index_count: u32,
    bind_group: usize,
}

struct OverlayTarget {
    surface: wgpu::Surface<'static>,
    config: wgpu::SurfaceConfiguration,
    depth: wgpu::TextureView,
    width: u32,
    height: u32,
}

pub struct ViewportRenderer {
    instance: wgpu::Instance,
    adapter: wgpu::Adapter,
    device: wgpu::Device,
    queue: wgpu::Queue,
    overlay: Option<OverlayTarget>,
    pipeline: wgpu::RenderPipeline,
    line_pipeline: wgpu::RenderPipeline,
    line_vertex_buffer: wgpu::Buffer,
    line_vertex_count: u32,
    grid_vertex_buffer: wgpu::Buffer,
    grid_vertex_count: u32,
    wire_pipeline: Option<wgpu::RenderPipeline>,
    show_wireframe: bool,
    grid_visible: bool,
    readback_buffer: Option<(u64, wgpu::Buffer)>,
    vertex_buffer: wgpu::Buffer,
    index_buffer: wgpu::Buffer,
    index_count: u32,
    uniform_buffer: wgpu::Buffer,
    bind_group_layout: wgpu::BindGroupLayout,
    sampler: wgpu::Sampler,
    default_bind_group: wgpu::BindGroup,
    section_bind_groups: Vec<wgpu::BindGroup>,
    draw_sections: Vec<DrawSection>,
    pose: Vec<Mat4>,
    width: u32,
    height: u32,
    color_texture: wgpu::Texture,
    color_view: wgpu::TextureView,
    depth_view: wgpu::TextureView,
    center: Vec3,
    radius: f32,
}

impl ViewportRenderer {
    pub fn new(width: u32, height: u32) -> Result<Self> {
        let width = width.max(1);
        let height = height.max(1);

        let instance = wgpu::Instance::new(wgpu::InstanceDescriptor {
            backends: wgpu::Backends::DX12 | wgpu::Backends::VULKAN,
            flags: wgpu::InstanceFlags::default(),
            memory_budget_thresholds: wgpu::MemoryBudgetThresholds::default(),
            backend_options: wgpu::BackendOptions::default(),
            display: Some(Box::new(WindowsDisplay)),
        });
        let adapter = pollster::block_on(instance.request_adapter(&wgpu::RequestAdapterOptions {
            power_preference: wgpu::PowerPreference::HighPerformance,
            compatible_surface: None,
            force_fallback_adapter: false,
            apply_limit_buckets: false,
        }))
        .context("no suitable wgpu adapter")?;
        let mut required_features = wgpu::Features::empty();
        if adapter
            .features()
            .contains(wgpu::Features::POLYGON_MODE_LINE)
        {
            required_features |= wgpu::Features::POLYGON_MODE_LINE;
        }
        let (device, queue) = pollster::block_on(adapter.request_device(&wgpu::DeviceDescriptor {
            label: Some("umodel-viewport"),
            required_features,
            ..Default::default()
        }))
        .context("failed to create wgpu device")?;

        let shader = device.create_shader_module(wgpu::ShaderModuleDescriptor {
            label: Some("umodel-viewport shader"),
            source: wgpu::ShaderSource::Wgsl(include_str!("shader.wgsl").into()),
        });

        let uniform_buffer = device.create_buffer(&wgpu::BufferDescriptor {
            label: Some("umodel-viewport uniforms"),
            size: mem::size_of::<Uniforms>() as u64,
            usage: wgpu::BufferUsages::UNIFORM | wgpu::BufferUsages::COPY_DST,
            mapped_at_creation: false,
        });

        let bind_group_layout = device.create_bind_group_layout(&wgpu::BindGroupLayoutDescriptor {
            label: Some("umodel-viewport bind group layout"),
            entries: &[
                wgpu::BindGroupLayoutEntry {
                    binding: 0,
                    visibility: wgpu::ShaderStages::VERTEX,
                    ty: wgpu::BindingType::Buffer {
                        ty: wgpu::BufferBindingType::Uniform,
                        has_dynamic_offset: false,
                        min_binding_size: None,
                    },
                    count: None,
                },
                wgpu::BindGroupLayoutEntry {
                    binding: 1,
                    visibility: wgpu::ShaderStages::FRAGMENT,
                    ty: wgpu::BindingType::Texture {
                        sample_type: wgpu::TextureSampleType::Float { filterable: true },
                        view_dimension: wgpu::TextureViewDimension::D2,
                        multisampled: false,
                    },
                    count: None,
                },
                wgpu::BindGroupLayoutEntry {
                    binding: 2,
                    visibility: wgpu::ShaderStages::FRAGMENT,
                    ty: wgpu::BindingType::Sampler(wgpu::SamplerBindingType::Filtering),
                    count: None,
                },
            ],
        });

        let sampler = device.create_sampler(&wgpu::SamplerDescriptor {
            label: Some("umodel-viewport sampler"),
            address_mode_u: wgpu::AddressMode::Repeat,
            address_mode_v: wgpu::AddressMode::Repeat,
            address_mode_w: wgpu::AddressMode::Repeat,
            mag_filter: wgpu::FilterMode::Linear,
            min_filter: wgpu::FilterMode::Linear,
            mipmap_filter: wgpu::MipmapFilterMode::Linear,
            ..Default::default()
        });

        let default_texture = ViewportTexture {
            width: 1,
            height: 1,
            rgba: vec![201, 207, 215, 255],
        };
        let default_bind_group = create_bind_group(
            &device,
            &queue,
            &bind_group_layout,
            &uniform_buffer,
            &sampler,
            &default_texture,
        )?;

        let pipeline_layout = device.create_pipeline_layout(&wgpu::PipelineLayoutDescriptor {
            label: Some("umodel-viewport pipeline layout"),
            bind_group_layouts: &[Some(&bind_group_layout)],
            immediate_size: 0,
        });
        let pipeline = device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
            label: Some("umodel-viewport pipeline"),
            layout: Some(&pipeline_layout),
            vertex: wgpu::VertexState {
                module: &shader,
                entry_point: Some("vs_main"),
                buffers: &[Some(Vertex::layout())],
                compilation_options: Default::default(),
            },
            fragment: Some(wgpu::FragmentState {
                module: &shader,
                entry_point: Some("fs_main"),
                targets: &[Some(wgpu::ColorTargetState {
                    format: wgpu::TextureFormat::Rgba8UnormSrgb,
                    blend: Some(wgpu::BlendState::REPLACE),
                    write_mask: wgpu::ColorWrites::ALL,
                })],
                compilation_options: Default::default(),
            }),
            primitive: wgpu::PrimitiveState {
                topology: wgpu::PrimitiveTopology::TriangleList,
                front_face: wgpu::FrontFace::Ccw,
                cull_mode: None,
                ..Default::default()
            },
            depth_stencil: Some(wgpu::DepthStencilState {
                format: DEPTH_FORMAT,
                depth_write_enabled: Some(true),
                depth_compare: Some(wgpu::CompareFunction::Less),
                stencil: Default::default(),
                bias: Default::default(),
            }),
            multisample: Default::default(),
            multiview_mask: None,
            cache: None,
        });

        let line_pipeline = device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
            label: Some("umodel-viewport line pipeline"),
            layout: Some(&pipeline_layout),
            vertex: wgpu::VertexState {
                module: &shader,
                entry_point: Some("vs_line"),
                buffers: &[Some(LineVertex::layout())],
                compilation_options: Default::default(),
            },
            fragment: Some(wgpu::FragmentState {
                module: &shader,
                entry_point: Some("fs_line"),
                targets: &[Some(wgpu::ColorTargetState {
                    format: wgpu::TextureFormat::Rgba8UnormSrgb,
                    blend: Some(wgpu::BlendState::REPLACE),
                    write_mask: wgpu::ColorWrites::ALL,
                })],
                compilation_options: Default::default(),
            }),
            primitive: wgpu::PrimitiveState {
                topology: wgpu::PrimitiveTopology::LineList,
                front_face: wgpu::FrontFace::Ccw,
                cull_mode: None,
                ..Default::default()
            },
            depth_stencil: Some(wgpu::DepthStencilState {
                format: DEPTH_FORMAT,
                depth_write_enabled: Some(false),
                depth_compare: Some(wgpu::CompareFunction::Always),
                stencil: Default::default(),
                bias: Default::default(),
            }),
            multisample: Default::default(),
            multiview_mask: None,
            cache: None,
        });

        let line_vertex_buffer = device.create_buffer(&wgpu::BufferDescriptor {
            label: Some("umodel-viewport line vertices"),
            size: (mem::size_of::<LineVertex>() * 2) as u64,
            usage: wgpu::BufferUsages::VERTEX | wgpu::BufferUsages::COPY_DST,
            mapped_at_creation: false,
        });

        let wire_pipeline = if device
            .features()
            .contains(wgpu::Features::POLYGON_MODE_LINE)
        {
            Some(
                device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
                    label: Some("umodel-viewport wireframe pipeline"),
                    layout: Some(&pipeline_layout),
                    vertex: wgpu::VertexState {
                        module: &shader,
                        entry_point: Some("vs_main"),
                        buffers: &[Some(Vertex::layout())],
                        compilation_options: Default::default(),
                    },
                    fragment: Some(wgpu::FragmentState {
                        module: &shader,
                        entry_point: Some("fs_wire"),
                        targets: &[Some(wgpu::ColorTargetState {
                            format: wgpu::TextureFormat::Rgba8UnormSrgb,
                            blend: Some(wgpu::BlendState::ALPHA_BLENDING),
                            write_mask: wgpu::ColorWrites::ALL,
                        })],
                        compilation_options: Default::default(),
                    }),
                    primitive: wgpu::PrimitiveState {
                        topology: wgpu::PrimitiveTopology::TriangleList,
                        front_face: wgpu::FrontFace::Ccw,
                        cull_mode: None,
                        polygon_mode: wgpu::PolygonMode::Line,
                        ..Default::default()
                    },
                    depth_stencil: Some(wgpu::DepthStencilState {
                        format: DEPTH_FORMAT,
                        depth_write_enabled: Some(false),
                        depth_compare: Some(wgpu::CompareFunction::LessEqual),
                        stencil: Default::default(),
                        bias: Default::default(),
                    }),
                    multisample: Default::default(),
                    multiview_mask: None,
                    cache: None,
                }),
            )
        } else {
            None
        };

        let grid_vertex_buffer = device.create_buffer(&wgpu::BufferDescriptor {
            label: Some("umodel-viewport grid vertices"),
            size: (mem::size_of::<LineVertex>() * 2) as u64,
            usage: wgpu::BufferUsages::VERTEX | wgpu::BufferUsages::COPY_DST,
            mapped_at_creation: false,
        });

        let (vertex_buffer, index_buffer, index_count) = create_cube(&device);
        let (color_texture, color_view, depth_view) = create_targets(&device, width, height);
        let mut renderer = Self {
            instance,
            adapter,
            device,
            queue,
            overlay: None,
            pipeline,
            line_pipeline,
            line_vertex_buffer,
            line_vertex_count: 0,
            grid_vertex_buffer,
            grid_vertex_count: 0,
            wire_pipeline,
            show_wireframe: false,
            grid_visible: true,
            readback_buffer: None,
            vertex_buffer,
            index_buffer,
            index_count,
            uniform_buffer,
            bind_group_layout,
            sampler,
            default_bind_group,
            section_bind_groups: Vec::new(),
            draw_sections: Vec::new(),
            pose: vec![Mat4::IDENTITY],
            width,
            height,
            color_texture,
            color_view,
            depth_view,
            center: Vec3::ZERO,
            radius: 1.8,
        };
        renderer.update_uniforms(OrbitCamera::default(), width as f32 / height as f32);
        Ok(renderer)
    }

    pub fn size(&self) -> (u32, u32) {
        (self.width, self.height)
    }

    /// Camera framing that shows the whole mesh from the front.
    pub fn default_camera(&self) -> OrbitCamera {
        OrbitCamera {
            yaw: 1.816,
            pitch: 0.16,
            distance: self.radius * 2.5,
            target: self.center,
        }
    }

    /// Stop drawing the mesh while keeping the renderer (and its targets) alive.
    pub fn clear(&mut self) {
        self.index_count = 0;
        self.draw_sections.clear();
        self.section_bind_groups.clear();
        self.pose.clear();
        self.pose.push(Mat4::IDENTITY);
        self.line_vertex_count = 0;
        self.center = Vec3::ZERO;
        self.radius = 1.8;
    }

    pub fn resize(&mut self, width: u32, height: u32) {
        let width = width.max(1);
        let height = height.max(1);
        if width == self.width && height == self.height {
            return;
        }
        self.width = width;
        self.height = height;
        let (texture, view, depth) = create_targets(&self.device, width, height);
        self.color_texture = texture;
        self.color_view = view;
        self.depth_view = depth;
    }

    /// Replace the currently displayed mesh with interleaved position/normal/UV data.
    pub fn set_mesh(
        &mut self,
        positions: &[[f32; 3]],
        normals: &[[f32; 3]],
        uvs: &[[f32; 2]],
        indices: &[u32],
    ) -> Result<()> {
        let sections = [ViewportSection {
            first_index: 0,
            index_count: indices.len() as u32,
            texture: None,
        }];
        self.set_mesh_sections(positions, normals, uvs, indices, &sections)
    }

    /// Replace the mesh and draw each section with its own base-colour texture.
    pub fn set_mesh_sections(
        &mut self,
        positions: &[[f32; 3]],
        normals: &[[f32; 3]],
        uvs: &[[f32; 2]],
        indices: &[u32],
        sections: &[ViewportSection],
    ) -> Result<()> {
        self.set_mesh_impl(positions, normals, uvs, indices, None, sections)
    }

    /// Replace the mesh with per-vertex bone influences for GPU skinning.
    pub fn set_mesh_sections_skinned(
        &mut self,
        positions: &[[f32; 3]],
        normals: &[[f32; 3]],
        uvs: &[[f32; 2]],
        indices: &[u32],
        bone_indices: &[[u16; 8]],
        bone_weights: &[[f32; 8]],
        sections: &[ViewportSection],
    ) -> Result<()> {
        self.set_mesh_impl(
            positions,
            normals,
            uvs,
            indices,
            Some((bone_indices, bone_weights)),
            sections,
        )
    }

    /// Show or hide the ground grid.
    pub fn set_grid_visible(&mut self, visible: bool) {
        self.grid_visible = visible;
    }

    /// Toggle the wireframe overlay (requires POLYGON_MODE_LINE support).
    pub fn set_wireframe(&mut self, enabled: bool) {
        self.show_wireframe = enabled && self.wire_pipeline.is_some();
    }

    pub fn wireframe_supported(&self) -> bool {
        self.wire_pipeline.is_some()
    }

    /// View-projection matrix used by the renderer for the given camera.
    pub fn view_projection(&self, camera: OrbitCamera) -> Mat4 {
        self.view_projection_for(camera, self.width as f32 / self.height as f32)
    }

    /// View-projection matrix for a custom target aspect ratio.
    pub fn view_projection_for(&self, camera: OrbitCamera, aspect: f32) -> Mat4 {
        let proj = Mat4::perspective_rh(
            45.0_f32.to_radians(),
            aspect,
            (camera.distance * 0.01).max(0.001),
            (camera.distance * 100.0).max(1.0),
        );
        let cos_pitch = camera.pitch.cos();
        let target = camera.target;
        let eye = target
            + Vec3::new(
                camera.distance * cos_pitch * camera.yaw.cos(),
                camera.distance * cos_pitch * camera.yaw.sin(),
                camera.distance * camera.pitch.sin(),
            );
        proj * Mat4::look_at_rh(eye, target, Vec3::Z)
    }

    fn rebuild_grid(&mut self, floor_z: f32) {
        let extent = (self.radius * 3.0).max(1.0);
        let step = extent / 10.0;
        let mut vertices = Vec::with_capacity(21 * 4);
        for i in -10..=10 {
            let offset = i as f32 * step;
            let color = if i == 0 {
                [0.52, 0.34, 0.18]
            } else if i % 5 == 0 {
                [0.24, 0.27, 0.33]
            } else {
                [0.13, 0.15, 0.19]
            };
            vertices.push(LineVertex {
                position: [offset, -extent, floor_z],
                color,
            });
            vertices.push(LineVertex {
                position: [offset, extent, floor_z],
                color,
            });
            vertices.push(LineVertex {
                position: [-extent, offset, floor_z],
                color,
            });
            vertices.push(LineVertex {
                position: [extent, offset, floor_z],
                color,
            });
        }
        self.grid_vertex_buffer =
            self.device
                .create_buffer_init(&wgpu::util::BufferInitDescriptor {
                    label: Some("umodel-viewport grid"),
                    contents: bytemuck::cast_slice(&vertices),
                    usage: wgpu::BufferUsages::VERTEX,
                });
        self.grid_vertex_count = vertices.len() as u32;
    }

    /// Replace the skeleton overlay line list. Points are consecutive pairs.
    pub fn set_skeleton_lines(&mut self, points: &[[f32; 3]]) {
        if points.len() < 2 {
            self.line_vertex_count = 0;
            return;
        }
        let mut vertices = Vec::with_capacity(points.len());
        for (index, point) in points.iter().enumerate() {
            let color = if index % 2 == 0 {
                [0.25, 0.9, 1.0]
            } else {
                [1.0, 0.82, 0.25]
            };
            vertices.push(LineVertex {
                position: *point,
                color,
            });
        }
        self.line_vertex_buffer =
            self.device
                .create_buffer_init(&wgpu::util::BufferInitDescriptor {
                    label: Some("umodel-viewport skeleton lines"),
                    contents: bytemuck::cast_slice(&vertices),
                    usage: wgpu::BufferUsages::VERTEX,
                });
        self.line_vertex_count = vertices.len() as u32;
    }

    /// Set the bone matrices used by the vertex shader. Missing entries are
    /// identity; extra entries beyond MAX_BONES are ignored.
    pub fn set_pose(&mut self, matrices: &[Mat4]) {
        self.pose.clear();
        self.pose
            .extend_from_slice(&matrices[..matrices.len().min(MAX_BONES)]);
        if self.pose.is_empty() {
            self.pose.push(Mat4::IDENTITY);
        }
    }

    fn set_mesh_impl(
        &mut self,
        positions: &[[f32; 3]],
        normals: &[[f32; 3]],
        uvs: &[[f32; 2]],
        indices: &[u32],
        bone_data: Option<(&[[u16; 8]], &[[f32; 8]])>,
        sections: &[ViewportSection],
    ) -> Result<()> {
        if positions.is_empty() || indices.is_empty() {
            return Err(anyhow::anyhow!("empty mesh"));
        }
        let n = positions.len();
        let mut verts = Vec::with_capacity(n);
        let mut min = Vec3::splat(f32::INFINITY);
        let mut max = Vec3::splat(f32::NEG_INFINITY);
        for i in 0..n {
            let p = positions[i];
            let normal = normals.get(i).copied().unwrap_or([0.0, 0.0, 1.0]);
            let uv = uvs.get(i).copied().unwrap_or([0.0, 0.0]);
            let (bone_indices, bone_weights) = match bone_data {
                Some((bone_indices, bone_weights))
                    if bone_indices.len() > i && bone_weights.len() > i =>
                {
                    let mut indices = bone_indices[i];
                    let mut weights = bone_weights[i];
                    for slot in 0..8 {
                        if indices[slot] as usize >= MAX_BONES {
                            indices[slot] = 0;
                            weights[slot] = 0.0;
                        }
                    }
                    (indices, weights)
                }
                _ => ([0; 8], [1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0]),
            };
            verts.push(Vertex {
                position: p,
                normal,
                uv,
                bone_indices,
                bone_weights,
            });
            let v = Vec3::from_array(p);
            min = min.min(v);
            max = max.max(v);
        }
        self.vertex_buffer = self
            .device
            .create_buffer_init(&wgpu::util::BufferInitDescriptor {
                label: Some("umodel-viewport mesh vertices"),
                contents: bytemuck::cast_slice(&verts),
                usage: wgpu::BufferUsages::VERTEX,
            });
        self.index_buffer = self
            .device
            .create_buffer_init(&wgpu::util::BufferInitDescriptor {
                label: Some("umodel-viewport mesh indices"),
                contents: bytemuck::cast_slice(indices),
                usage: wgpu::BufferUsages::INDEX,
            });
        self.index_count = indices.len() as u32;

        self.section_bind_groups.clear();
        self.draw_sections.clear();
        for section in sections {
            let bind_group = match &section.texture {
                Some(texture) => {
                    let bind_group = create_bind_group(
                        &self.device,
                        &self.queue,
                        &self.bind_group_layout,
                        &self.uniform_buffer,
                        &self.sampler,
                        texture,
                    )?;
                    self.section_bind_groups.push(bind_group);
                    self.section_bind_groups.len()
                }
                None => 0,
            };
            self.draw_sections.push(DrawSection {
                first_index: section.first_index,
                index_count: section.index_count,
                bind_group,
            });
        }
        if self.draw_sections.is_empty() {
            self.draw_sections.push(DrawSection {
                first_index: 0,
                index_count: indices.len() as u32,
                bind_group: 0,
            });
        }

        self.center = (min + max) * 0.5;
        let size = (max - min).length();
        self.radius = (size * 0.5).max(0.1);
        self.rebuild_grid(min.z);
        Ok(())
    }

    fn update_uniforms(&mut self, camera: OrbitCamera, aspect: f32) {
        let proj = Mat4::perspective_rh(
            45.0_f32.to_radians(),
            aspect,
            (camera.distance * 0.01).max(0.001),
            (camera.distance * 100.0).max(1.0),
        );
        let cos_pitch = camera.pitch.cos();
        let target = camera.target;
        let eye = target
            + Vec3::new(
                camera.distance * cos_pitch * camera.yaw.cos(),
                camera.distance * cos_pitch * camera.yaw.sin(),
                camera.distance * camera.pitch.sin(),
            );
        let view = Mat4::look_at_rh(eye, target, Vec3::Z);
        let model = Mat4::IDENTITY;
        let view_proj = proj * view;
        let mut bones = [Mat4::IDENTITY.to_cols_array_2d(); MAX_BONES];
        for (index, matrix) in self.pose.iter().take(MAX_BONES).enumerate() {
            bones[index] = matrix.to_cols_array_2d();
        }
        let uniforms = Uniforms {
            view_proj: view_proj.to_cols_array_2d(),
            model: model.to_cols_array_2d(),
            bones,
        };
        self.queue
            .write_buffer(&self.uniform_buffer, 0, bytemuck::bytes_of(&uniforms));
    }

    fn record_pass(
        &self,
        encoder: &mut wgpu::CommandEncoder,
        color_view: &wgpu::TextureView,
        depth_view: &wgpu::TextureView,
    ) {
        let mut pass = encoder.begin_render_pass(&wgpu::RenderPassDescriptor {
            label: Some("umodel-viewport pass"),
            color_attachments: &[Some(wgpu::RenderPassColorAttachment {
                view: color_view,
                depth_slice: None,
                resolve_target: None,
                ops: wgpu::Operations {
                    load: wgpu::LoadOp::Clear(wgpu::Color {
                        r: 0.05,
                        g: 0.06,
                        b: 0.08,
                        a: 1.0,
                    }),
                    store: wgpu::StoreOp::Store,
                },
            })],
            depth_stencil_attachment: Some(wgpu::RenderPassDepthStencilAttachment {
                view: depth_view,
                depth_ops: Some(wgpu::Operations {
                    load: wgpu::LoadOp::Clear(1.0),
                    store: wgpu::StoreOp::Store,
                }),
                stencil_ops: None,
            }),
            timestamp_writes: None,
            occlusion_query_set: None,
            multiview_mask: None,
        });
        if self.grid_visible && self.grid_vertex_count > 0 {
            pass.set_pipeline(&self.line_pipeline);
            pass.set_bind_group(0, &self.default_bind_group, &[]);
            pass.set_vertex_buffer(0, self.grid_vertex_buffer.slice(..));
            pass.draw(0..self.grid_vertex_count, 0..1);
        }
        pass.set_pipeline(&self.pipeline);
        pass.set_vertex_buffer(0, self.vertex_buffer.slice(..));
        pass.set_index_buffer(self.index_buffer.slice(..), wgpu::IndexFormat::Uint32);
        for section in &self.draw_sections {
            if section.index_count == 0 {
                continue;
            }
            let bind_group = if section.bind_group == 0 {
                &self.default_bind_group
            } else {
                &self.section_bind_groups[section.bind_group - 1]
            };
            pass.set_bind_group(0, bind_group, &[]);
            let end = section.first_index + section.index_count;
            pass.draw_indexed(section.first_index..end, 0, 0..1);
        }
        if self.show_wireframe {
            if let Some(wire) = &self.wire_pipeline {
                pass.set_pipeline(wire);
                pass.set_bind_group(0, &self.default_bind_group, &[]);
                pass.set_vertex_buffer(0, self.vertex_buffer.slice(..));
                pass.set_index_buffer(self.index_buffer.slice(..), wgpu::IndexFormat::Uint32);
                for section in &self.draw_sections {
                    if section.index_count == 0 {
                        continue;
                    }
                    let bind_group = if section.bind_group == 0 {
                        &self.default_bind_group
                    } else {
                        &self.section_bind_groups[section.bind_group - 1]
                    };
                    pass.set_bind_group(0, bind_group, &[]);
                    let end = section.first_index + section.index_count;
                    pass.draw_indexed(section.first_index..end, 0, 0..1);
                }
            }
        }
        if self.line_vertex_count > 0 {
            pass.set_pipeline(&self.line_pipeline);
            pass.set_bind_group(0, &self.default_bind_group, &[]);
            pass.set_vertex_buffer(0, self.line_vertex_buffer.slice(..));
            pass.draw(0..self.line_vertex_count, 0..1);
        }
    }

    /// Attach a native window surface for direct GPU presentation.
    pub fn attach_overlay(
        &mut self,
        window_handle: raw_window_handle::RawWindowHandle,
    ) -> Result<()> {
        let surface = unsafe {
            self.instance
                .create_surface_unsafe(wgpu::SurfaceTargetUnsafe::RawHandle {
                    raw_display_handle: None,
                    raw_window_handle: window_handle,
                })?
        };
        let caps = surface.get_capabilities(&self.adapter);
        let format = wgpu::TextureFormat::Rgba8UnormSrgb;
        if !caps.formats.contains(&format) {
            return Err(anyhow::anyhow!(
                "overlay surface does not support Rgba8UnormSrgb; available: {:?}",
                caps.formats
            ));
        }
        // Prefer a non-blocking present mode so presenting the viewport does
        // not stall the GPUI UI thread on the swapchain's vsync.
        let present_mode = if caps.present_modes.contains(&wgpu::PresentMode::Mailbox) {
            wgpu::PresentMode::Mailbox
        } else if caps.present_modes.contains(&wgpu::PresentMode::Immediate) {
            wgpu::PresentMode::Immediate
        } else {
            wgpu::PresentMode::Fifo
        };
        let config = wgpu::SurfaceConfiguration {
            usage: wgpu::TextureUsages::RENDER_ATTACHMENT,
            format,
            color_space: wgpu::SurfaceColorSpace::Auto,
            width: self.width,
            height: self.height,
            present_mode,
            alpha_mode: caps.alpha_modes[0],
            view_formats: Vec::new(),
            desired_maximum_frame_latency: 2,
        };
        surface.configure(&self.device, &config);
        if std::env::var("UMODEL_PERF_DEBUG").is_ok() {
            eprintln!(
                "viewport overlay: format={:?} present={:?} available={:?}",
                format, present_mode, caps.present_modes
            );
        }
        let depth = create_depth_view(&self.device, config.width, config.height);
        self.overlay = Some(OverlayTarget {
            surface,
            config,
            depth,
            width: self.width,
            height: self.height,
        });
        Ok(())
    }

    pub fn overlay_attached(&self) -> bool {
        self.overlay.is_some()
    }

    /// Render and present directly to the attached overlay surface.
    pub fn render_overlay(&mut self, camera: OrbitCamera, width: u32, height: u32) -> Result<()> {
        if width == 0 || height == 0 {
            return Ok(());
        }
        self.update_uniforms(camera, width as f32 / height as f32);
        let Some(mut overlay) = self.overlay.take() else {
            return Err(anyhow::anyhow!("no overlay surface attached"));
        };
        if overlay.width != width || overlay.height != height {
            overlay.width = width;
            overlay.height = height;
            overlay.config.width = width;
            overlay.config.height = height;
            overlay.surface.configure(&self.device, &overlay.config);
            overlay.depth = create_depth_view(&self.device, width, height);
        }
        let frame = match overlay.surface.get_current_texture() {
            wgpu::CurrentSurfaceTexture::Success(texture)
            | wgpu::CurrentSurfaceTexture::Suboptimal(texture) => texture,
            wgpu::CurrentSurfaceTexture::Timeout | wgpu::CurrentSurfaceTexture::Occluded => {
                self.overlay = Some(overlay);
                return Ok(());
            }
            wgpu::CurrentSurfaceTexture::Outdated => {
                overlay.surface.configure(&self.device, &overlay.config);
                self.overlay = Some(overlay);
                return Ok(());
            }
            wgpu::CurrentSurfaceTexture::Lost | wgpu::CurrentSurfaceTexture::Validation => {
                self.overlay = Some(overlay);
                return Err(anyhow::anyhow!("overlay surface was lost"));
            }
        };
        let view = frame
            .texture
            .create_view(&wgpu::TextureViewDescriptor::default());
        let mut encoder = self
            .device
            .create_command_encoder(&wgpu::CommandEncoderDescriptor {
                label: Some("umodel-viewport overlay encoder"),
            });
        self.record_pass(&mut encoder, &view, &overlay.depth);
        self.queue.submit(Some(encoder.finish()));
        self.queue.present(frame);
        self.overlay = Some(overlay);
        Ok(())
    }

    /// Render one frame with the given orbit camera and return RGBA8 pixels.
    pub fn render_rgba(&mut self, camera: OrbitCamera) -> Result<Vec<u8>> {
        self.update_uniforms(camera, self.width as f32 / self.height as f32);
        let bytes_per_pixel = 4u32;
        let unpadded_bytes_per_row = self.width * bytes_per_pixel;
        let align = wgpu::COPY_BYTES_PER_ROW_ALIGNMENT;
        let padded_bytes_per_row = unpadded_bytes_per_row.div_ceil(align) * align;
        let output_buffer_size = (padded_bytes_per_row * self.height) as u64;
        if self
            .readback_buffer
            .as_ref()
            .map(|(size, _)| *size != output_buffer_size)
            .unwrap_or(true)
        {
            self.readback_buffer = Some((
                output_buffer_size,
                self.device.create_buffer(&wgpu::BufferDescriptor {
                    label: Some("umodel-viewport readback"),
                    size: output_buffer_size,
                    usage: wgpu::BufferUsages::COPY_DST | wgpu::BufferUsages::MAP_READ,
                    mapped_at_creation: false,
                }),
            ));
        }
        let output_buffer = self.readback_buffer.as_ref().unwrap().1.clone();

        let mut encoder = self
            .device
            .create_command_encoder(&wgpu::CommandEncoderDescriptor {
                label: Some("umodel-viewport encoder"),
            });
        {
            let mut pass = encoder.begin_render_pass(&wgpu::RenderPassDescriptor {
                label: Some("umodel-viewport pass"),
                color_attachments: &[Some(wgpu::RenderPassColorAttachment {
                    view: &self.color_view,
                    depth_slice: None,
                    resolve_target: None,
                    ops: wgpu::Operations {
                        load: wgpu::LoadOp::Clear(wgpu::Color {
                            r: 0.05,
                            g: 0.06,
                            b: 0.08,
                            a: 1.0,
                        }),
                        store: wgpu::StoreOp::Store,
                    },
                })],
                depth_stencil_attachment: Some(wgpu::RenderPassDepthStencilAttachment {
                    view: &self.depth_view,
                    depth_ops: Some(wgpu::Operations {
                        load: wgpu::LoadOp::Clear(1.0),
                        store: wgpu::StoreOp::Store,
                    }),
                    stencil_ops: None,
                }),
                timestamp_writes: None,
                occlusion_query_set: None,
                multiview_mask: None,
            });
            if self.grid_visible && self.grid_vertex_count > 0 {
                pass.set_pipeline(&self.line_pipeline);
                pass.set_bind_group(0, &self.default_bind_group, &[]);
                pass.set_vertex_buffer(0, self.grid_vertex_buffer.slice(..));
                pass.draw(0..self.grid_vertex_count, 0..1);
            }
            pass.set_pipeline(&self.pipeline);
            pass.set_vertex_buffer(0, self.vertex_buffer.slice(..));
            pass.set_index_buffer(self.index_buffer.slice(..), wgpu::IndexFormat::Uint32);
            for section in &self.draw_sections {
                if section.index_count == 0 {
                    continue;
                }
                let bind_group = if section.bind_group == 0 {
                    &self.default_bind_group
                } else {
                    &self.section_bind_groups[section.bind_group - 1]
                };
                pass.set_bind_group(0, bind_group, &[]);
                let end = section.first_index + section.index_count;
                pass.draw_indexed(section.first_index..end, 0, 0..1);
            }
            if self.show_wireframe {
                if let Some(wire) = &self.wire_pipeline {
                    pass.set_pipeline(wire);
                    pass.set_bind_group(0, &self.default_bind_group, &[]);
                    pass.set_vertex_buffer(0, self.vertex_buffer.slice(..));
                    pass.set_index_buffer(self.index_buffer.slice(..), wgpu::IndexFormat::Uint32);
                    for section in &self.draw_sections {
                        if section.index_count == 0 {
                            continue;
                        }
                        let bind_group = if section.bind_group == 0 {
                            &self.default_bind_group
                        } else {
                            &self.section_bind_groups[section.bind_group - 1]
                        };
                        pass.set_bind_group(0, bind_group, &[]);
                        let end = section.first_index + section.index_count;
                        pass.draw_indexed(section.first_index..end, 0, 0..1);
                    }
                }
            }
            if self.line_vertex_count > 0 {
                pass.set_pipeline(&self.line_pipeline);
                pass.set_bind_group(0, &self.default_bind_group, &[]);
                pass.set_vertex_buffer(0, self.line_vertex_buffer.slice(..));
                pass.draw(0..self.line_vertex_count, 0..1);
            }
        }
        encoder.copy_texture_to_buffer(
            wgpu::TexelCopyTextureInfo {
                texture: &self.color_texture,
                mip_level: 0,
                origin: wgpu::Origin3d::ZERO,
                aspect: wgpu::TextureAspect::All,
            },
            wgpu::TexelCopyBufferInfo {
                buffer: &output_buffer,
                layout: wgpu::TexelCopyBufferLayout {
                    offset: 0,
                    bytes_per_row: Some(padded_bytes_per_row),
                    rows_per_image: Some(self.height),
                },
            },
            wgpu::Extent3d {
                width: self.width,
                height: self.height,
                depth_or_array_layers: 1,
            },
        );
        self.queue.submit(Some(encoder.finish()));

        let slice = output_buffer.slice(..);
        let (sender, receiver) = std::sync::mpsc::channel();
        slice.map_async(wgpu::MapMode::Read, move |result| {
            let _ = sender.send(result);
        });
        self.device.poll(wgpu::PollType::wait_indefinitely())?;
        receiver.recv().context("readback channel closed")??;
        let mapped = slice.get_mapped_range()?;
        let mut rgba = Vec::with_capacity((self.width * self.height * 4) as usize);
        for row in 0..self.height {
            let start = (row * padded_bytes_per_row) as usize;
            let end = start + unpadded_bytes_per_row as usize;
            rgba.extend_from_slice(&mapped[start..end]);
        }
        drop(mapped);
        output_buffer.unmap();
        Ok(rgba)
    }
}

fn create_bind_group(
    device: &wgpu::Device,
    queue: &wgpu::Queue,
    layout: &wgpu::BindGroupLayout,
    uniform_buffer: &wgpu::Buffer,
    sampler: &wgpu::Sampler,
    texture: &ViewportTexture,
) -> Result<wgpu::BindGroup> {
    if texture.width == 0 || texture.height == 0 {
        return Err(anyhow::anyhow!("texture has no pixels"));
    }
    let expected = texture.width as usize * texture.height as usize * 4;
    if texture.rgba.len() < expected {
        return Err(anyhow::anyhow!(
            "texture buffer is {} bytes, expected {expected}",
            texture.rgba.len()
        ));
    }
    let gpu_texture = device.create_texture(&wgpu::TextureDescriptor {
        label: Some("umodel-viewport base texture"),
        size: wgpu::Extent3d {
            width: texture.width,
            height: texture.height,
            depth_or_array_layers: 1,
        },
        mip_level_count: 1,
        sample_count: 1,
        dimension: wgpu::TextureDimension::D2,
        format: wgpu::TextureFormat::Rgba8UnormSrgb,
        usage: wgpu::TextureUsages::TEXTURE_BINDING | wgpu::TextureUsages::COPY_DST,
        view_formats: &[],
    });
    queue.write_texture(
        wgpu::TexelCopyTextureInfo {
            texture: &gpu_texture,
            mip_level: 0,
            origin: wgpu::Origin3d::ZERO,
            aspect: wgpu::TextureAspect::All,
        },
        &texture.rgba[..expected],
        wgpu::TexelCopyBufferLayout {
            offset: 0,
            bytes_per_row: Some(texture.width * 4),
            rows_per_image: Some(texture.height),
        },
        wgpu::Extent3d {
            width: texture.width,
            height: texture.height,
            depth_or_array_layers: 1,
        },
    );
    let view = gpu_texture.create_view(&wgpu::TextureViewDescriptor::default());
    Ok(device.create_bind_group(&wgpu::BindGroupDescriptor {
        label: Some("umodel-viewport textured bind group"),
        layout,
        entries: &[
            wgpu::BindGroupEntry {
                binding: 0,
                resource: uniform_buffer.as_entire_binding(),
            },
            wgpu::BindGroupEntry {
                binding: 1,
                resource: wgpu::BindingResource::TextureView(&view),
            },
            wgpu::BindGroupEntry {
                binding: 2,
                resource: wgpu::BindingResource::Sampler(sampler),
            },
        ],
    }))
}

fn create_cube(device: &wgpu::Device) -> (wgpu::Buffer, wgpu::Buffer, u32) {
    let vertices: [Vertex; 8] = [
        Vertex {
            position: [-1.0, -1.0, -1.0],
            normal: [0.0, 0.0, -1.0],
            uv: [0.0, 0.0],
            bone_indices: [0; 8],
            bone_weights: [1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0],
        },
        Vertex {
            position: [1.0, -1.0, -1.0],
            normal: [0.0, 0.0, -1.0],
            uv: [1.0, 0.0],
            bone_indices: [0; 8],
            bone_weights: [1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0],
        },
        Vertex {
            position: [1.0, 1.0, -1.0],
            normal: [0.0, 0.0, -1.0],
            uv: [1.0, 1.0],
            bone_indices: [0; 8],
            bone_weights: [1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0],
        },
        Vertex {
            position: [-1.0, 1.0, -1.0],
            normal: [0.0, 0.0, -1.0],
            uv: [0.0, 1.0],
            bone_indices: [0; 8],
            bone_weights: [1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0],
        },
        Vertex {
            position: [-1.0, -1.0, 1.0],
            normal: [0.0, 0.0, 1.0],
            uv: [0.0, 0.0],
            bone_indices: [0; 8],
            bone_weights: [1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0],
        },
        Vertex {
            position: [1.0, -1.0, 1.0],
            normal: [0.0, 0.0, 1.0],
            uv: [1.0, 0.0],
            bone_indices: [0; 8],
            bone_weights: [1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0],
        },
        Vertex {
            position: [1.0, 1.0, 1.0],
            normal: [0.0, 0.0, 1.0],
            uv: [1.0, 1.0],
            bone_indices: [0; 8],
            bone_weights: [1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0],
        },
        Vertex {
            position: [-1.0, 1.0, 1.0],
            normal: [0.0, 0.0, 1.0],
            uv: [0.0, 1.0],
            bone_indices: [0; 8],
            bone_weights: [1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0],
        },
    ];
    let indices: [u32; 36] = [
        0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6, 0, 4, 5, 0, 5, 1, 3, 2, 6, 3, 6, 7, 0, 3, 7, 0, 7, 4,
        1, 5, 6, 1, 6, 2,
    ];
    let vertex_buffer = device.create_buffer_init(&wgpu::util::BufferInitDescriptor {
        label: Some("umodel-viewport cube vertices"),
        contents: bytemuck::cast_slice(&vertices),
        usage: wgpu::BufferUsages::VERTEX,
    });
    let index_buffer = device.create_buffer_init(&wgpu::util::BufferInitDescriptor {
        label: Some("umodel-viewport cube indices"),
        contents: bytemuck::cast_slice(&indices),
        usage: wgpu::BufferUsages::INDEX,
    });
    (vertex_buffer, index_buffer, indices.len() as u32)
}

fn create_targets(
    device: &wgpu::Device,
    width: u32,
    height: u32,
) -> (wgpu::Texture, wgpu::TextureView, wgpu::TextureView) {
    let color = device.create_texture(&wgpu::TextureDescriptor {
        label: Some("umodel-viewport color"),
        size: wgpu::Extent3d {
            width,
            height,
            depth_or_array_layers: 1,
        },
        mip_level_count: 1,
        sample_count: 1,
        dimension: wgpu::TextureDimension::D2,
        format: wgpu::TextureFormat::Rgba8UnormSrgb,
        usage: wgpu::TextureUsages::RENDER_ATTACHMENT | wgpu::TextureUsages::COPY_SRC,
        view_formats: &[],
    });
    let color_view = color.create_view(&wgpu::TextureViewDescriptor::default());
    let depth = device.create_texture(&wgpu::TextureDescriptor {
        label: Some("umodel-viewport depth"),
        size: wgpu::Extent3d {
            width,
            height,
            depth_or_array_layers: 1,
        },
        mip_level_count: 1,
        sample_count: 1,
        dimension: wgpu::TextureDimension::D2,
        format: DEPTH_FORMAT,
        usage: wgpu::TextureUsages::RENDER_ATTACHMENT,
        view_formats: &[],
    });
    let depth_view = depth.create_view(&wgpu::TextureViewDescriptor::default());
    (color, color_view, depth_view)
}

fn create_depth_view(device: &wgpu::Device, width: u32, height: u32) -> wgpu::TextureView {
    let depth = device.create_texture(&wgpu::TextureDescriptor {
        label: Some("umodel-viewport overlay depth"),
        size: wgpu::Extent3d {
            width: width.max(1),
            height: height.max(1),
            depth_or_array_layers: 1,
        },
        mip_level_count: 1,
        sample_count: 1,
        dimension: wgpu::TextureDimension::D2,
        format: DEPTH_FORMAT,
        usage: wgpu::TextureUsages::RENDER_ATTACHMENT,
        view_formats: &[],
    });
    depth.create_view(&wgpu::TextureViewDescriptor::default())
}
