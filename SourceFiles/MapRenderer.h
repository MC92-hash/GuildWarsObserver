#pragma once
#include <functional>
#include "InputManager.h"
#include "ReplayHotkeys.h"
#include "GuiGlobalConstants.h"
#include "Camera.h"
#include "MeshManager.h"
#include "TextureManager.h"
#include "VertexShader.h"
#include "SkinnedVertexShader.h"
#include "PixelShader.h"
#include "PerFrameCB.h"
#include "PerCameraCB.h"
#include "PerTerrainCB.h"
#include "PerSkyCB.h"
#include "CheckerboardTexture.h"
#include "Terrain.h"
#include "BlendStateManager.h"
#include "RasterizerStateManager.h"
#include "DepthStencilStateManager.h"
#include "DeviceResources.h"
#include "FFNA_MapFile.h"
#include "AnimatedMeshInstance.h"
#include "Animation/AnimationController.h"
#include "Animation/AnimationClip.h"
#include "Animation/Skeleton.h"
#include <array>
#include <algorithm>
#include <cmath>

struct MapAnimatedProp
{
    std::shared_ptr<GW::Animation::AnimationController> controller;
    std::shared_ptr<GW::Animation::AnimationClip> clip;
    std::vector<std::shared_ptr<AnimatedMeshInstance>> meshes;
    std::vector<PerObjectCB> perObjectCBs;
    std::vector<int> staticMeshIds;
    PixelShaderType pixelShaderType = PixelShaderType::OldModel;
    bool active = false;

    uint8_t  doorType = 0;
    size_t   openSegmentIndex = 0;
    size_t   closeSegmentIndex = 0;
    // When true, the "closed" pose is frame 0 of the open segment (paused) rather
    // than the end of a dedicated close segment. Opening simply plays the open
    // segment once from that frame. Used by the Burning Isle gates.
    bool     closedAtOpenStart = false;
    // When true, the open animation loops indefinitely (instead of playing once).
    bool     loopOnOpen = false;

    std::vector<std::pair<int,int>> mirrorBonePairs;
    // Reflection plane (model-space X) used when mirroring bones. 0 = reflect about
    // the model origin (default). Set to the door's symmetry plane when the two
    // leaves are not centered on the origin.
    float mirrorPlaneX = 0.f;
    bool doubleSided = false;

    // --- Procedural double-hinge (for doors whose panel geometry is rigged to a
    // static bone, so the .dat can't swing them). Each panel's vertices are re-skinned
    // onto a synthetic slot whose matrix is a pure rotation about a vertical (Y) axis
    // through the panel's hinge. The swing angle is driven by the door's open progress
    // (controller normalized time), mirrored between the two leaves so they open
    // symmetrically. Slot indices: hingeStaticSlot (identity), hingeLeftSlot,
    // hingeRightSlot are laid out immediately past the real bones.
    bool     proceduralHinge = false;
    uint32_t hingeStaticSlot = 0;
    uint32_t hingeLeftSlot = 0;
    uint32_t hingeRightSlot = 0;
    XMFLOAT3 hingeLeftPivot{ 0,0,0 };
    XMFLOAT3 hingeRightPivot{ 0,0,0 };
    float    hingeMaxAngle = 0.f;   // radians; left = +angle, right = -angle

    // --- Procedural grow (Druid's Isle vine bridges). The .dat clip does NOT deform the
    // visible mesh (all its motion is in unused particle bones), and the geometry is
    // already a full-length static bridge. So we synthesize the "grow forward" by scaling
    // the whole mesh along its length axis (growAxis) from a near-end anchor (growAnchor):
    // at growProgress 0 the bridge is collapsed to the anchor, at 1 it is full length.
    // Per-bone arch: each bone gets a vertical (Y) offset following a sine curve based on
    // its normalized position along the bridge, giving a realistic arch shape.
    bool     proceduralGrow = false;
    XMFLOAT3 growAnchor{ 0,0,0 };   // model-space near end (grow origin)
    int      growAxis = 0;          // 0 = X, 1 = Y, 2 = Z (length axis in model space)
    float    growProgress = 0.f;
    float    growDuration = 1.5f;
    // Final length as a fraction of the asset's natural span. Applied on top of
    // growProgress and about the same anchor, so trimming length only pulls the far
    // end back toward the anchored (cliff) end and leaves the start position alone.
    float    growLengthScale = 1.f;
    float    growArchHeight = 0.f;  // peak Y displacement at bridge center (model-space)
    std::vector<float> growBoneNormPos; // per-bone normalized position [0,1] along length

    std::vector<bool> submeshVisibility;

    bool IsSubmeshVisible(size_t idx) const {
        return idx < submeshVisibility.size() ? submeshVisibility[idx] : true;
    }
};

using namespace DirectX;

class MapRenderer
{
public:
    // The fixed sun every map is drawn with outside the Natural light mode (about 44 deg above the
    // horizon, toward -x), and its specular. Named so a host that moves them can put them back
    // exactly.
    static constexpr XMFLOAT3 kDefaultLightDirection{1.0f, -0.98f, 0.0f};
    static constexpr XMFLOAT4 kDefaultLightSpecular{0.1f, 0.1f, 0.1f, 1.0f};

    bool m_disableMovementInput = false;
    float m_replayPlaybackSpeed = 1.0f;
    // The replay's timeline in seconds, or < 0 outside a replay. When set, a looping background
    // prop's pose is read off it: paused with the replay, at its speed, the same pose after a seek.
    double m_replayTimelineSeconds = -1.0;
    // THE GROUND FLOOR OF THE USER CAMERA: when >= 0, the camera is held at least this far above the
    // terrain under it after every move of the frame (wheel, drag, keyboard), so it can never be
    // panned or zoomed underground. < 0 = off. Gw.exe pushes its own camera out of the terrain with
    // a radius of 50 (GmCam 4F7AB0), which is what the replay uses.
    float m_cameraGroundClearance = -1.0f;

    // Reconstructed from Gw.exe gameplay camera path (GmView_UpdateCameraFrustum + Frame_SetCameraFovAndZFar).
    static constexpr float kGwDefaultCameraFovDegrees = 50.0f;
    static constexpr float kGwDefaultCameraNearZ = 10.0f;
    static constexpr float kGwDefaultCameraFarZ = 200000.0f;

    MapRenderer(ID3D11Device* device, ID3D11DeviceContext* deviceContext, InputManager* input_manager)
        : m_device(device)
        , m_deviceContext(deviceContext)
        , m_input_manager(input_manager)
    {
        m_mesh_manager = std::make_unique<MeshManager>(m_device, m_deviceContext);
        m_texture_manager = std::make_unique<TextureManager>(m_device, m_deviceContext);
        m_blend_state_manager = std::make_unique<BlendStateManager>(m_device, m_deviceContext);
        m_rasterizer_state_manager = std::make_unique<RasterizerStateManager>(m_device, m_deviceContext);
        m_stencil_state_manager = std::make_unique<DepthStencilStateManager>(m_device, m_deviceContext);
        m_user_camera = std::make_unique<Camera>();
    }

    void Initialize(const float viewport_width, const float viewport_height,
                    float fov_degrees = kGwDefaultCameraFovDegrees)
    {
        // Initialize cameras
        float aspect_ratio = viewport_width / viewport_height;
        m_user_camera->SetFrustumAsPerspective(
            static_cast<float>(fov_degrees * XM_PI / 180.0f),
            aspect_ratio,
            kGwDefaultCameraNearZ,
            kGwDefaultCameraFarZ,
            true);
        const auto pos = FXMVECTOR{ 0, 8500, 0, 0 };
        const auto target = FXMVECTOR{ 1000, 6000, 1000, 0 };
        const auto world_up = FXMVECTOR{ 0, 1, 0, 0 };
        m_user_camera->LookAt(pos, target, world_up);

        m_input_manager->AddMouseMoveListener(m_user_camera.get());

        // Setup lighting
        m_directionalLight.ambient = XMFLOAT4(0.5f, 0.5f, 0.5f, 1.0f);
        m_directionalLight.diffuse = XMFLOAT4(0.5f, 0.5f, 0.5f, 1.0f);
        m_directionalLight.specular = kDefaultLightSpecular;
        m_directionalLight.direction = kDefaultLightDirection;
        m_directionalLight.pad = 0.0f;

        // Create and initialize the VertexShader
        m_vertex_shader = std::make_unique<VertexShader>(m_device, m_deviceContext);
        m_vertex_shader->Initialize(L"VertexShader.hlsl");

        // Create and initialize the Skinned VertexShader for animated models
        m_skinned_vertex_shader = std::make_unique<SkinnedVertexShader>(m_device, m_deviceContext);
        m_skinned_vertex_shader->Initialize();

        // Create and initialize the Pixel Shaders
        if (!m_pixel_shaders.contains(PixelShaderType::OldModel))
        {
            m_pixel_shaders[PixelShaderType::OldModel] =
                std::make_unique<PixelShader>(m_device, m_deviceContext);
            m_pixel_shaders[PixelShaderType::OldModel]->Initialize(PixelShaderType::OldModel);
        }

        if (!m_pixel_shaders.contains(PixelShaderType::NewModel))
        {
            m_pixel_shaders[PixelShaderType::NewModel] =
                std::make_unique<PixelShader>(m_device, m_deviceContext);
            m_pixel_shaders[PixelShaderType::NewModel]->Initialize(PixelShaderType::NewModel);
        }

        if (!m_pixel_shaders.contains(PixelShaderType::PickingShader))
        {
            m_pixel_shaders[PixelShaderType::PickingShader] =
                std::make_unique<PixelShader>(m_device, m_deviceContext);
            m_pixel_shaders[PixelShaderType::PickingShader]->Initialize(PixelShaderType::PickingShader);
        }

        if (!m_pixel_shaders.contains(PixelShaderType::TerrainRev))
        {
            m_pixel_shaders[PixelShaderType::TerrainRev] =
                std::make_unique<PixelShader>(m_device, m_deviceContext);
            m_pixel_shaders[PixelShaderType::TerrainRev]->Initialize(PixelShaderType::TerrainRev);
        }

        if (!m_pixel_shaders.contains(PixelShaderType::TerrainTileChecker))
        {
            m_pixel_shaders[PixelShaderType::TerrainTileChecker] =
                std::make_unique<PixelShader>(m_device, m_deviceContext);
            m_pixel_shaders[PixelShaderType::TerrainTileChecker]->Initialize(PixelShaderType::TerrainTileChecker);
        }

        if (!m_pixel_shaders.contains(PixelShaderType::Sky))
        {
            m_pixel_shaders[PixelShaderType::Sky] =
                std::make_unique<PixelShader>(m_device, m_deviceContext);
            m_pixel_shaders[PixelShaderType::Sky]->Initialize(PixelShaderType::Sky);
        }

        if (!m_pixel_shaders.contains(PixelShaderType::Clouds))
        {
            m_pixel_shaders[PixelShaderType::Clouds] =
                std::make_unique<PixelShader>(m_device, m_deviceContext);
            m_pixel_shaders[PixelShaderType::Clouds]->Initialize(PixelShaderType::Clouds);
        }
        
        if (!m_pixel_shaders.contains(PixelShaderType::Water))
        {
            m_pixel_shaders[PixelShaderType::Water] =
                std::make_unique<PixelShader>(m_device, m_deviceContext);
            m_pixel_shaders[PixelShaderType::Water]->Initialize(PixelShaderType::Water);
        }

        if (!m_pixel_shaders.contains(PixelShaderType::Shore))
        {
            m_pixel_shaders[PixelShaderType::Shore] =
                std::make_unique<PixelShader>(m_device, m_deviceContext);
            m_pixel_shaders[PixelShaderType::Shore]->Initialize(PixelShaderType::Shore);
        }

        if (!m_pixel_shaders.contains(PixelShaderType::OldModelShadowMap))
        {
            m_pixel_shaders[PixelShaderType::OldModelShadowMap] =
                std::make_unique<PixelShader>(m_device, m_deviceContext);
            m_pixel_shaders[PixelShaderType::OldModelShadowMap]->Initialize(PixelShaderType::OldModelShadowMap);
        }

        if (!m_pixel_shaders.contains(PixelShaderType::OldModelReflection))
        {
            m_pixel_shaders[PixelShaderType::OldModelReflection] =
                std::make_unique<PixelShader>(m_device, m_deviceContext);
            m_pixel_shaders[PixelShaderType::OldModelReflection]->Initialize(PixelShaderType::OldModelReflection);
        }

        if (!m_pixel_shaders.contains(PixelShaderType::NewModelShadowMap))
        {
            m_pixel_shaders[PixelShaderType::NewModelShadowMap] =
                std::make_unique<PixelShader>(m_device, m_deviceContext);
            m_pixel_shaders[PixelShaderType::NewModelShadowMap]->Initialize(PixelShaderType::NewModelShadowMap);
        }

        if (!m_pixel_shaders.contains(PixelShaderType::NewModelReflection))
        {
            m_pixel_shaders[PixelShaderType::NewModelReflection] =
                std::make_unique<PixelShader>(m_device, m_deviceContext);
            m_pixel_shaders[PixelShaderType::NewModelReflection]->Initialize(PixelShaderType::NewModelReflection);
        }

        if (!m_pixel_shaders.contains(PixelShaderType::TerrainReflectionTexturedWithShadows))
        {
            m_pixel_shaders[PixelShaderType::TerrainReflectionTexturedWithShadows] =
                std::make_unique<PixelShader>(m_device, m_deviceContext);
            m_pixel_shaders[PixelShaderType::TerrainReflectionTexturedWithShadows]->Initialize(PixelShaderType::TerrainReflectionTexturedWithShadows);
        }

        if (!m_pixel_shaders.contains(PixelShaderType::TerrainShadowMap))
        {
            m_pixel_shaders[PixelShaderType::TerrainShadowMap] =
                std::make_unique<PixelShader>(m_device, m_deviceContext);
            m_pixel_shaders[PixelShaderType::TerrainShadowMap]->Initialize(PixelShaderType::TerrainShadowMap);
        }

        // Set up the constant buffer for the camera
        D3D11_BUFFER_DESC buffer_desc = {};
        buffer_desc.Usage = D3D11_USAGE_DYNAMIC;
        buffer_desc.ByteWidth = sizeof(PerFrameCB);
        buffer_desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        buffer_desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        m_device->CreateBuffer(&buffer_desc, nullptr, m_per_frame_cb.GetAddressOf());

        buffer_desc.ByteWidth = sizeof(PerCameraCB);
        m_device->CreateBuffer(&buffer_desc, nullptr, m_per_camera_cb.GetAddressOf());

        buffer_desc.ByteWidth = sizeof(PerTerrainCB);
        m_device->CreateBuffer(&buffer_desc, nullptr, m_per_terrain_cb.GetAddressOf());

        buffer_desc.ByteWidth = sizeof(PerSkyCB);
        m_device->CreateBuffer(&buffer_desc, nullptr, m_per_sky_cb.GetAddressOf());

        //
        m_deviceContext->VSSetConstantBuffers(PER_FRAME_CB_SLOT, 1, m_per_frame_cb.GetAddressOf());
        m_deviceContext->VSSetConstantBuffers(PER_CAMERA_CB_SLOT, 1, m_per_camera_cb.GetAddressOf());
        m_deviceContext->VSSetConstantBuffers(PER_TERRAIN_CB_SLOT, 1, m_per_terrain_cb.GetAddressOf());

        m_deviceContext->VSSetShader(m_vertex_shader->GetShader(), nullptr, 0);
        m_deviceContext->IASetInputLayout(m_vertex_shader->GetInputLayout());

        m_deviceContext->PSSetConstantBuffers(PER_FRAME_CB_SLOT, 1, m_per_frame_cb.GetAddressOf());
        m_deviceContext->PSSetConstantBuffers(PER_CAMERA_CB_SLOT, 1, m_per_camera_cb.GetAddressOf());
        m_deviceContext->PSSetConstantBuffers(PER_TERRAIN_CB_SLOT, 1, m_per_terrain_cb.GetAddressOf());
        m_deviceContext->PSSetConstantBuffers(PER_SKY_CB_SLOT, 1, m_per_sky_cb.GetAddressOf());

        // Set the pixel shader and sampler state
        m_deviceContext->PSSetSamplers(0, 1, m_pixel_shaders[PixelShaderType::OldModel]->GetSamplerState());
        m_deviceContext->PSSetSamplers(1, 1, m_pixel_shaders[PixelShaderType::OldModel]->GetSamplerStateShadow());

        m_deviceContext->PSSetShader(m_pixel_shaders[PixelShaderType::OldModel]->GetShader(), nullptr, 0);

        InitializeWaterFresnelLUT();
    }

    Camera* GetCamera() { return m_user_camera.get(); }

    ID3D11VertexShader* GetVertexShader() const { return m_vertex_shader->GetShader(); }
    ID3D11InputLayout*  GetInputLayout()  const { return m_vertex_shader->GetInputLayout(); }
    ID3D11PixelShader*  GetDefaultPixelShader() const
    {
        auto it = m_pixel_shaders.find(PixelShaderType::OldModel);
        return it != m_pixel_shaders.end() ? it->second->GetShader() : nullptr;
    }

    // Camera override for model viewer mode
    void SetCameraOverride(const DirectX::XMMATRIX& view, const DirectX::XMMATRIX& proj, const DirectX::XMFLOAT3& pos)
    {
        m_cameraOverrideActive = true;
        DirectX::XMStoreFloat4x4(&m_cameraOverrideView, view);
        DirectX::XMStoreFloat4x4(&m_cameraOverrideProj, proj);
        m_cameraOverridePos = pos;
    }

    void ClearCameraOverride()
    {
        m_cameraOverrideActive = false;
    }

    bool IsCameraOverrideActive() const { return m_cameraOverrideActive; }

    // A HELD override belongs to a host that sets the camera itself every frame and draws the world
    // through it: the main loop's per-frame reset (MapBrowser::Update, outside the model viewer)
    // leaves it in place. Cleared by the host when it lets the camera go.
    void SetCameraOverrideHeld(bool held) { m_cameraOverrideHeld = held; }
    bool IsCameraOverrideHeld() const { return m_cameraOverrideHeld; }

    // The override as it stands, for a caller that borrows the camera for an offscreen picture and
    // must put it back afterwards (clearing it instead hands the next frame's world the window's
    // own camera). Returns whether an override is active.
    bool GetCameraOverride(DirectX::XMFLOAT4X4& view, DirectX::XMFLOAT4X4& proj, DirectX::XMFLOAT3& pos) const
    {
        view = m_cameraOverrideView;
        proj = m_cameraOverrideProj;
        pos = m_cameraOverridePos;
        return m_cameraOverrideActive;
    }

    void SetFrustumAsPerspective(float fovY, float aspectRatio, float zNear, float zFar,
                                 bool reverse_z = true)
    {
        m_user_camera->SetFrustumAsPerspective(fovY, aspectRatio, zNear, zFar, reverse_z);
    }

    void SetPerspectiveToGwGameplayDefaults()
    {
        m_user_camera->SetFrustumAsPerspective(
            static_cast<float>(kGwDefaultCameraFovDegrees * XM_PI / 180.0f),
            m_user_camera->GetAspectRatio(),
            kGwDefaultCameraNearZ,
            kGwDefaultCameraFarZ,
            true);
    }

    // Vertical FOV in degrees (replay / observer camera); preserves aspect and clip planes.
    void SetPerspectiveFovDegrees(float fov_degrees)
    {
        fov_degrees = std::clamp(fov_degrees, 30.0f, 90.0f);
        m_user_camera->SetFrustumAsPerspective(
            fov_degrees * XM_PI / 180.0f,
            m_user_camera->GetAspectRatio(),
            kGwDefaultCameraNearZ,
            kGwDefaultCameraFarZ,
            true);
    }
    void SetFrustumAsOrthographic(float view_width, float view_height, float near_z, float far_z,
                                  bool reverse_z = true)
    {
        m_user_camera->SetFrustumAsOrthographic(view_width, view_height, near_z, far_z, reverse_z);
    }

    void SetDirectionalLight(DirectionalLight new_directional_light)
    {
        // Compare the new direction with the current direction
        if (m_directionalLight.direction.x != new_directional_light.direction.x ||
            m_directionalLight.direction.y != new_directional_light.direction.y ||
            m_directionalLight.direction.z != new_directional_light.direction.z)
        {
            m_should_rerender_shadows = true; // Set to true only if the direction has changed
        }

        m_directionalLight = new_directional_light;
        m_per_frame_cb_changed = true;
    }


    const DirectionalLight GetDirectionalLight() { return m_directionalLight; }
    // The frame's clock as last uploaded, so a pass that re-uploads the per-frame buffer keeps it.
    float GetLastTimeElapsed() const { return m_last_time_elapsed; }

    // THE ENVIRONMENT LIGHT GAIN FOR THE MAP. A plain multiplier on the light the terrain and the
    // world's own models receive, 1.0 by default, owned by the user. It is deliberately NOT part
    // of the DirectionalLight: that light is shared with every other pass in the frame, and the
    // composed characters' rules are settled against it. `Render` below switches the gain on for
    // the world pass and off again immediately afterwards, so nothing drawn after the world - the
    // characters, their weapons, the agent models, the emissive sub-pass - can see it.
    void SetMapLightGain(float gain)
    {
        if (!(gain > 0.0f)) gain = 1.0f;
        if (m_map_light_gain == gain) return;
        m_map_light_gain = gain;
        m_per_frame_cb_changed = true;
    }
    float GetMapLightGain() const { return m_map_light_gain; }

    PerSkyCB GetPerSkyCB() const { return m_per_sky_cb_data; }
    void SetPerSkyCB(const PerSkyCB& sky_cb) { m_per_sky_cb_data = sky_cb; }

    void UpdateTerrainWaterLevel(float new_water_level)
    {
        m_has_manual_water_level_override = true;
        m_water_level = new_water_level;
        if (!m_terrain) {
            return;
        }

        auto cb = m_terrain->m_per_terrain_cb;
        cb.water_level = m_water_level;
        m_terrain->m_per_terrain_cb = cb;
        PushPerTerrainCBUpdate();
    }

    float GetWaterLevel() { return m_water_level; }

    void UpdateTerrainTexturePadding(float padding_x, float padding_y)
    {
        if (!m_terrain) {
            return;
        }

        auto cb = m_terrain->m_per_terrain_cb;
        cb.terrain_texture_pad_x = padding_x;
        cb.terrain_texture_pad_y = padding_y;
        m_terrain->m_per_terrain_cb = cb;
        PushPerTerrainCBUpdate();
    }

    void UpdateWaterProperties(const EnvSubChunk6& water_settings, const EnvSubChunk7* wind_settings = nullptr)
    {
        if (!m_terrain) {
            return;
        }

        m_has_manual_water_level_override = false;
        m_has_water_settings = true;
        m_water_surface_base_height = water_settings.water_surface_base_height;
        m_water_wave_amplitude = water_settings.water_wave_amplitude;
        m_water_technique = water_settings.ComputeWaterTechnique();
        m_water_flow_dir = DecodeWaterFlowDirection(wind_settings);
        m_water_reflection_runtime_allowed =
            WaterTechniqueSupportsReflection(m_water_technique) &&
            water_settings.AllowsReflectionByAlpha();
        m_water_level = m_water_surface_base_height;

        auto& cb = m_terrain->m_per_terrain_cb;
        cb.water_level = m_water_level;
        // Water params are stored in the map env chunk (tag 6, size 0x39) and then consumed by MapWater_render.
        // Our D3D11 water PS reimplements the captured GW ps_1_1(texbem) behavior, so we pass the *file* values
        // using the same semantics the shader expects:
        // - secondaryTexScale/secondarySpeed feed stage0 (bump/du-dv) UVs (0.0005 scale, 0.02 anim speed)
        // - primaryTexScale/primarySpeed feed stage3 (pattern/base) UVs (0.00025 scale, 0.01 anim speed)
        // - bump-env matrix diagonal uses secondaryTexScale * 0.04 (matches captured D3DTSS_BUMPENVMAT00/11)
        cb.water_color_tex_scale = water_settings.water_primary_tex_scale;
        cb.water_color_tex_speed = water_settings.water_primary_speed;
        cb.water_distortion_tex_scale = water_settings.water_secondary_tex_scale;
        cb.water_distortion_tex_speed = water_settings.water_secondary_speed;
        cb.water_distortion_scale = water_settings.water_secondary_tex_scale;
        cb.water_fresnel = water_settings.water_fresnel;
        cb.water_specular_scale = water_settings.water_specular_scale;
        cb.water_technique = m_water_technique;
        // Runtime parameter usage in GW differs by path:
        // - technique 4: projection remap scalar (+0x28)
        // - fixed-function legacy path (mode 0 + no primary layer): we use this as a boolean marker
        //   for shader-side alpha behavior parity in GWMB's single-pass approximation.
        cb.water_runtime_param_28 = water_settings.UsesLegacyFixedFunctionWaterPath() ? 1.0f : 0.0f;
        cb.color0 = DirectX::XMFLOAT4(
            water_settings.water_absorption_red / 255.0f,
            water_settings.water_absorption_green / 255.0f,
            water_settings.water_absorption_blue / 255.0f,
            water_settings.water_absorption_alpha / 255.0f);
        cb.color1 = DirectX::XMFLOAT4(
            water_settings.water_pattern_red / 255.0f,
            water_settings.water_pattern_green / 255.0f,
            water_settings.water_pattern_blue / 255.0f,
            water_settings.water_pattern_alpha / 255.0f);
        cb.water_flow_dir[0] = m_water_flow_dir.x;
        cb.water_flow_dir[1] = m_water_flow_dir.y;
        cb.water_flow_padding[0] = 0.0f;
        cb.water_flow_padding[1] = 0.0f;

        // GW renders with finalized runtime water params, not always raw tag-6 values.
        // On some maps (including fixed-function water paths) speed fields > 1.0 behave
        // like period-like encodings and must be inverted to match in-game scroll rates.
        if (cb.water_distortion_tex_speed > 1.0f) {
            cb.water_distortion_tex_speed = 1.0f / cb.water_distortion_tex_speed;
        }
        if (cb.water_color_tex_speed > 1.0f) {
            cb.water_color_tex_speed = 1.0f / cb.water_color_tex_speed;
        }

        m_terrain->m_per_terrain_cb = cb;
        PushPerTerrainCBUpdate();
    }


    Terrain* GetTerrain() { return m_terrain; }

    // The terrain height at (x, z), the point first clamped into the map: get_height_at itself
    // indexes outside its grid for a point west or south of the map. False without a terrain.
    bool TryGetGroundHeight(float x, float z, float& height) const
    {
        if (!m_terrain || m_terrain->m_grid_dim_x < 2 || m_terrain->m_grid_dim_z < 2) return false;
        const auto& b = m_terrain->m_bounds;
        height = m_terrain->get_height_at(std::clamp(x, b.map_min_x, b.map_max_x),
                                          std::clamp(z, b.map_min_z, b.map_max_z));
        return true;
    }

    void SetTerrain(Terrain* terrain, int texture_atlas_id)
    {
        m_should_rerender_shadows = true;
        if (m_is_terrain_mesh_set)
        {
            UnsetTerrain();
        }

        auto mesh = terrain->get_mesh();
        mesh->num_textures = 1;
        m_terrain_mesh_id = m_mesh_manager->AddCustomMesh(mesh, m_terrain_current_pixel_shader_type);
        m_mesh_manager->SetMeshShouldRender(m_terrain_mesh_id, false); // We'll render it manually.
        m_terrain_texture_atlas_id = texture_atlas_id;

        PerObjectCB terrainPerObjectData;
        terrainPerObjectData.num_uv_texture_pairs = mesh->num_textures;
        for (int i = 0; i < mesh->uv_coord_indices.size(); i++)
        {
            int index0 = i / 4;
            int index1 = i % 4;

            terrainPerObjectData.uv_indices[index0][index1] = (uint32_t)mesh->uv_coord_indices[i];
            terrainPerObjectData.texture_indices[index0][index1] = (uint32_t)mesh->tex_indices[i];
            terrainPerObjectData.blend_flags[index0][index1] = (uint32_t)mesh->blend_flags[i];
            terrainPerObjectData.texture_types[index0][index1] = (uint32_t)mesh->texture_types[i];
        }
        m_mesh_manager->UpdateMeshPerObjectData(m_terrain_mesh_id, terrainPerObjectData);

        terrain->m_per_terrain_cb =
            PerTerrainCB(terrain->m_grid_dim_x, terrain->m_grid_dim_z, terrain->m_bounds.map_min_x,
                terrain->m_bounds.map_max_x, terrain->m_bounds.map_min_y, terrain->m_bounds.map_max_y,
                terrain->m_bounds.map_min_z, terrain->m_bounds.map_max_z, m_water_level, 0.03, 0.03, { 0 });

        D3D11_MAPPED_SUBRESOURCE mappedResourceFrame;
        ZeroMemory(&mappedResourceFrame, sizeof(D3D11_MAPPED_SUBRESOURCE));
        m_deviceContext->Map(m_per_terrain_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mappedResourceFrame);
        memcpy(mappedResourceFrame.pData, &terrain->m_per_terrain_cb, sizeof(PerTerrainCB));
        m_deviceContext->Unmap(m_per_terrain_cb.Get(), 0);

        // Create checkered texture so the user can choose to render the terrain with the checkered pixel shader.
        int texture_tile_size = 96;
        int texture_width = texture_tile_size * 2;
        int texture_height = texture_tile_size * 2;
        auto color_choice1 = CheckerboardTexture::ColorChoice::White;
        auto color_choice2 = CheckerboardTexture::ColorChoice::DimGray;
        CheckerboardTexture checkerboard_texture(texture_width, texture_height, texture_tile_size, color_choice1, color_choice2, 1.0f);
        m_terrain_checkered_texture_id =
            m_texture_manager->AddTexture((void*)checkerboard_texture.getData().data(), texture_width,
                texture_height, DXGI_FORMAT_R8G8B8A8_UNORM, 3214972 + (int)color_choice1 * 20 + (int)color_choice2);

        if (m_terrain_texture_atlas_id < 0)
        {
            m_mesh_manager->SetTexturesForMesh(
                m_terrain_mesh_id, { m_texture_manager->GetTexture(m_terrain_checkered_texture_id) }, 0);
        }
        else
        {
            m_mesh_manager->SetTexturesForMesh(
                m_terrain_mesh_id, { m_texture_manager->GetTexture(m_terrain_texture_atlas_id) }, 0);
        }

        // Now we create a texture used for splatting (blending terrain textures)
        const auto& texture_index_grid = terrain->get_texture_index_grid();
        const auto& terrain_shadow_map_grid = terrain->get_terrain_shadow_map_grid();

        // Create a 2D texture from the texture_index_grid
        texture_width = terrain->m_grid_dim_x;
        texture_height = terrain->m_grid_dim_z;
        std::vector<uint8_t> terain_texture_data(texture_width * texture_height);
        std::vector<uint8_t> terrain_shadow_map_data(texture_width * texture_height);
        for (int i = 0; i < texture_height; ++i)
        {
            for (int j = 0; j < texture_width; ++j)
            {
                terain_texture_data[i * texture_width + j] = texture_index_grid[i][j];
                terrain_shadow_map_data[i * texture_width + j] = terrain_shadow_map_grid[i][j];
            }
        }

        // Create the texture and add it to the texture manager
        m_terrain_texture_indices_id = m_texture_manager->AddTexture(
            terain_texture_data.data(), texture_width, texture_height, DXGI_FORMAT_R8_UNORM, -1);

        m_terrain_shadow_map_id = m_texture_manager->AddTexture(
            terrain_shadow_map_data.data(), texture_width, texture_height, DXGI_FORMAT_R8_UNORM, -1);

        m_mesh_manager->SetTexturesForMesh(m_terrain_mesh_id,
            { m_texture_manager->GetTexture(m_terrain_texture_indices_id) }, 1);
        m_mesh_manager->SetTexturesForMesh(
            m_terrain_mesh_id, { m_texture_manager->GetTexture(m_terrain_shadow_map_id) }, 2);

        m_terrain = terrain;
        m_is_terrain_mesh_set = true;
    }

    void UnsetTerrain()
    {
        if (m_is_terrain_mesh_set)
        {
            m_mesh_manager->RemoveMesh(m_terrain_mesh_id);
            m_is_terrain_mesh_set = false;
            m_terrain = nullptr;
            m_terrain_mesh_id = -1;
        }
        else
        {
            m_terrain = nullptr;
            m_terrain_mesh_id = -1;
        }

        for (const auto& [model_id, model_prop_ids] : m_prop_mesh_ids)
        {
            for (const auto mesh_id : model_prop_ids)
            {
                m_mesh_manager->RemoveMesh(mesh_id);
            }
        }

        for (const auto& mesh_id : extra_mesh_ids) {
            m_mesh_manager->RemoveMesh(mesh_id);
        }

        m_prop_mesh_ids.clear();
        extra_mesh_ids.clear();
        m_animated_props.clear();
        m_terrain_checkered_texture_id = -1;
        m_terrain_texture_indices_id = -1;
        m_terrain_shadow_map_id = -1;
        m_terrain_texture_atlas_id = -1;
    }

    void ClearMapAuxiliaryMeshes()
    {
        if (m_sky_mesh_id >= 0)
        {
            m_mesh_manager->RemoveMesh(m_sky_mesh_id);
            m_sky_mesh_id = -1;
        }

        if (m_clouds_mesh_id >= 0)
        {
            m_mesh_manager->RemoveMesh(m_clouds_mesh_id);
            m_clouds_mesh_id = -1;
        }

        if (m_water_mesh_id >= 0)
        {
            m_mesh_manager->RemoveMesh(m_water_mesh_id);
            m_water_mesh_id = -1;
        }
        m_has_water_settings = false;
        m_has_manual_water_level_override = false;
        m_water_reflection_runtime_allowed = false;
        m_water_technique = 0;
        m_water_flow_dir = DirectX::XMFLOAT2(0.70710677f, 0.70710677f);

        for (const auto mesh_id : m_shore_mesh_ids)
        {
            m_mesh_manager->RemoveMesh(mesh_id);
        }
        m_shore_mesh_ids.clear();
        should_render_shore_mesh_id.clear();

        for (const auto mesh_id : m_pathfinding_mesh_ids)
        {
            m_mesh_manager->RemoveMesh(mesh_id);
        }
        m_pathfinding_mesh_ids.clear();
        m_pathfinding_plane_mesh_ids.clear();
        should_render_pathfinding_mesh_id.clear();
    }

    void ClearSceneForModeSwitch()
    {
        UnsetTerrain();
        ClearMapAuxiliaryMeshes();
        m_should_rerender_shadows = true;
    }

    void SetTerrainMeshId(int terrain_mesh_id) { m_terrain_mesh_id = terrain_mesh_id; }
    int GetTerrainMeshId() { return m_terrain_mesh_id; }
    
    void SetSkyMeshId(int sky_mesh_id) { m_sky_mesh_id = sky_mesh_id; }
    int GetSkyMeshId() { return m_sky_mesh_id; }

    void SetCloudsMeshId(int clouds_mesh_id) { m_clouds_mesh_id = clouds_mesh_id; }
    int GetCloudsMeshId() { return m_clouds_mesh_id; }

    void SetWaterMeshId(int water_mesh_id) { m_water_mesh_id = water_mesh_id; }
    int GetWaterMeshId() { return m_water_mesh_id; }

    // A prop consists of 1+ sub models/meshes.
    std::vector<int> AddProp(std::vector<Mesh> meshes, std::vector<PerObjectCB>& per_object_cbs,
        uint32_t model_id, PixelShaderType pixel_shader_type)
    {
        m_should_rerender_shadows = true;
        std::vector<int> mesh_ids;
        for (int i = 0; i < meshes.size(); i++)
        {
            const auto& mesh = meshes[i];
            auto& per_object_cb = per_object_cbs[i];

            int mesh_id = m_mesh_manager->AddCustomMesh(mesh, pixel_shader_type);
            per_object_cb.object_id = mesh_id;
            m_mesh_manager->UpdateMeshPerObjectData(mesh_id, per_object_cb);
            mesh_ids.push_back(mesh_id);
        }

        const auto it = m_prop_mesh_ids.find(model_id);
        if (it != m_prop_mesh_ids.end()) {
            it->second.insert(it->second.end(), mesh_ids.begin(), mesh_ids.end());
        }
        else {
            m_prop_mesh_ids.emplace(model_id, mesh_ids);
        }

        return mesh_ids;
    }

    void ClearProps() {
        m_should_rerender_shadows = true;
        for (const auto mesh_ids : m_prop_mesh_ids) {
            for (const auto mesh_id : mesh_ids.second) {
                m_mesh_manager->RemoveMesh(mesh_id);
            }
        }

        m_prop_mesh_ids.clear();
        m_background_mesh_ids.clear();   // they were props, and went with them
    }

    // BACKGROUND MESHES: props (already added with AddProp) that are the scene's painted backdrop -
    // a picture of sky and distance wrapped round the set, as the game's character-select scenes
    // have. They are drawn in the order given, straight after the sky and with the depth test off,
    // and left out of the prop passes, so every other surface draws over them wherever it stands.
    // Their per-object data should carry bit 12 of highlight_state, which keeps the haze off them.
    // ClearProps forgets them.
    void SetBackgroundMeshIds(const std::vector<int>& mesh_ids)
    {
        m_background_mesh_ids = mesh_ids;
        for (const int mesh_id : m_background_mesh_ids)
            m_mesh_manager->SetMeshShouldRender(mesh_id, false);   // drawn by RenderWorld only
    }

    // Unbinds the shadow map SRV from slot 0 to avoid D3D11 validation errors
    // when switching from map rendering to standalone model rendering
    void ClearShadowMapBinding() {
        ID3D11ShaderResourceView* nullSRV = nullptr;
        m_deviceContext->PSSetShaderResources(0, 1, &nullSRV);
    }

    void SetShore(std::vector<Mesh>& shore_meshes, std::vector<ID3D11ShaderResourceView*> textures, std::vector<PerObjectCB>& object_cbs, PixelShaderType pixel_shader_type)
    {
        for (const auto mesh_id : m_shore_mesh_ids)
        {
            m_mesh_manager->RemoveMesh(mesh_id);
        }
        m_shore_mesh_ids.clear();
        should_render_shore_mesh_id.clear();

        for (int i = 0; i < shore_meshes.size(); i++)
        {
            const auto& mesh = shore_meshes[i];

            int mesh_id = m_mesh_manager->AddCustomMesh(mesh, pixel_shader_type);
            m_mesh_manager->SetTexturesForMesh(mesh_id, textures, 3);
            m_mesh_manager->UpdateMeshPerObjectData(mesh_id, object_cbs[i]);
            SetMeshShouldRender(mesh_id, false); // don't render with props. Will only render when called "manually".
            m_shore_mesh_ids.push_back(mesh_id);
            should_render_shore_mesh_id.insert({ mesh_id, true }); // this is how we can select individually which shore meshes to render.
        }
    }

    void SetShoreMeshIdShouldRender(int mesh_id, bool should_render) {
        auto it = should_render_shore_mesh_id.find(mesh_id);
        if (it != should_render_shore_mesh_id.end()) {
            it->second = should_render;
        }
    }

    bool GetShoreMeshIdShouldRender(int mesh_id) {
        auto it = should_render_shore_mesh_id.find(mesh_id);
        if (it != should_render_shore_mesh_id.end()) {
            return it->second;
        }

        return false;
    }

    int GetObjectId(ID3D11Texture2D* picking_target, const int x, const int y) const
    {
        return m_mesh_manager->GetPickedObjectId(m_deviceContext, picking_target, x, y);
    }

    std::map<uint32_t, std::vector<int>>& GetPropsMeshIds() { return m_prop_mesh_ids; }
    std::vector<int>& GetShoreMeshIds() { return m_shore_mesh_ids; }

    PixelShaderType GetTerrainPixelShaderType() { return m_terrain_current_pixel_shader_type; }
    void SetTerrainPixelShaderType(PixelShaderType pixel_shader_type)
    {
        if (m_is_terrain_mesh_set)
        {
            if (pixel_shader_type == PixelShaderType::TerrainTileChecker)
            {
                m_mesh_manager->ChangeMeshPixelShaderType(m_terrain_mesh_id, PixelShaderType::TerrainTileChecker);
                m_terrain_current_pixel_shader_type = PixelShaderType::TerrainTileChecker;
            }
            else
            {
                m_mesh_manager->ChangeMeshPixelShaderType(m_terrain_mesh_id, PixelShaderType::TerrainRev);
                m_mesh_manager->SetTexturesForMesh(
                    m_terrain_mesh_id, { m_texture_manager->GetTexture(m_terrain_texture_atlas_id) }, 0);
                m_terrain_current_pixel_shader_type = PixelShaderType::TerrainRev;
            }
        }
    }

    void OnViewPortChanged(const float viewport_width, const float viewport_height)
    {
        m_user_camera->OnViewPortChanged(viewport_width, viewport_height);
    }

    RasterizerStateType GetCurrentRasterizerState()
    {
        return m_rasterizer_state_manager->GetCurrentRasterizerState();
    }
    void SwitchRasterizerState(RasterizerStateType state)
    {
        m_rasterizer_state_manager->SetRasterizerState(state);
    }

    // Pass-throughs for a caller that draws a mesh itself (MeshInstance::Draw) rather than through
    // the render batch, and therefore has to set and restore the pipeline state around its own
    // draw. The batch's own state handling is untouched.
    void SetDepthStencilState(DepthStencilStateType state)
    {
        m_stencil_state_manager->SetDepthStencilState(state);
    }
    void SetBlendState(BlendState state)
    {
        m_blend_state_manager->SetBlendState(state);
    }

    void SetMeshShouldRender(int mesh_id, bool should_render)
    {
        m_should_rerender_shadows = true;
        m_mesh_manager->SetMeshShouldRender(mesh_id, should_render);
    }

    bool GetMeshShouldRender(int mesh_id) const { return m_mesh_manager->GetMeshShouldRender(mesh_id); }

    TextureManager* GetTextureManager() { return m_texture_manager.get(); }
    MeshManager* GetMeshManager() { return m_mesh_manager.get(); }

    ID3D11ShaderResourceView* GetWaterFresnelLUTSRV() const { return m_water_fresnel_lut_srv.Get(); }

    void SetLODQuality(const LODQuality new_lod_quality) {
        m_lod_quality = new_lod_quality;
    }

    LODQuality GetLODQuality() const {
        return m_lod_quality;
    }

    void SetShouldRenderSky(bool should_render_sky) { m_should_render_sky = should_render_sky; }
    bool GetShouldRenderSky() { return m_should_render_sky; }

    void SetSkyHeight(float sky_height) { m_sky_height = sky_height; }
    float GetSkyHeight() { return m_sky_height; }

    void SetClearColor(XMFLOAT4 clear_color) { m_clear_color = clear_color; }
    XMFLOAT4& GetClearColor() { return m_clear_color; }

    void SetFogStart(float fog_start) { m_fog_start = fog_start; }
    void SetFogEnd(float fog_end) { m_fog_end = fog_end; }
    void SetFogStartY(float fog_start_y) { m_fog_start_y = fog_start_y; }
    void SetFogEndY(float fog_end_y) { m_fog_end_y = fog_end_y; }

    float GetFogStart() const { return m_fog_start; }
    float GetFogEnd() const { return m_fog_end; }
    float GetFogStartY() const { return m_fog_start_y; }
    float GetFogEndY() const { return m_fog_end_y; }

    void SetShouldRenderShadows(bool should_render_shadows) { m_should_render_shadows = should_render_shadows; }
    void SetShouldRenderWaterReflection(bool should_render_reflection) { m_should_render_water_reflection = should_render_reflection; }
    // Whether a map's prop texture layers take the 2X modulate. Per map, not per model - see the
    // note on FFNA_MapFile::modulate_2x. Only the PUBLIC model pixel shaders read it; the composed
    // character pass binds its own program and is deliberately not affected.
    void SetPropModulate2x(bool on) { m_prop_modulate_2x = on; m_per_frame_cb_changed = true; }
    // Flag bit 6: the host has put the Natural light into the DirectionalLight, so the terrain may
    // draw it (see PerFrameCB.h).
    void SetNaturalMapLight(bool on)
    {
        if (m_natural_map_light == on) return;
        m_natural_map_light = on;
        m_per_frame_cb_changed = true;
    }
    bool GetPropModulate2x() const { return m_prop_modulate_2x; }

    void SetShouldRenderFog(bool should_render_fog) { m_should_render_fog = should_render_fog; }
    void SetShouldRerenderShadows(bool should_rerender_shadows) { m_should_rerender_shadows = should_rerender_shadows; }
    void SetShouldRenderShadowsForModels(bool should_render_shadows) { m_should_render_shadows_for_models = should_render_shadows; }

    bool GetShouldRenderShadows() { return m_should_render_shadows; }
    bool GetShouldRenderWaterReflection() { return m_should_render_water_reflection; }
    bool GetShouldRenderWaterReflectionEffective() const
    {
        return m_should_render_water_reflection && m_water_reflection_runtime_allowed;
    }
    bool GetShouldRenderFog() { return m_should_render_fog; }
    bool GetShouldRerenderShadows() { return m_should_rerender_shadows; }
    bool GetShouldRenderShadowsForModels() { return m_should_render_shadows_for_models; }

    void SetShouldUsePickingShaderForModels(bool should_use_picking_shader_for_models) { m_should_use_picking_shader_for_models = should_use_picking_shader_for_models; }
    bool GetShouldUsePickingShaderForModels() { return m_should_use_picking_shader_for_models; }

    void SetShouldRenderShoreWaves(bool should_render_shore_waves) { m_should_render_shore_waves = should_render_shore_waves; }
    bool GetShouldRenderShoreWaves() { return m_should_render_shore_waves; }

    void SetShouldRenderPathfinding(bool should_render_pathfinding) { m_should_render_pathfinding = should_render_pathfinding; }
    bool GetShouldRenderPathfinding() { return m_should_render_pathfinding; }

    void SetWireframeMode(bool wireframe) { m_wireframe_mode = wireframe; }
    bool GetWireframeMode() const { return m_wireframe_mode; }

    void SetPathfinding(std::vector<Mesh>& pathfinding_meshes, const std::vector<uint32_t>& plane_sizes, PixelShaderType pixel_shader_type)
    {
        for (const auto mesh_id : m_pathfinding_mesh_ids)
        {
            m_mesh_manager->RemoveMesh(mesh_id);
        }
        m_pathfinding_mesh_ids.clear();
        m_pathfinding_plane_mesh_ids.clear();
        should_render_pathfinding_mesh_id.clear();

        const float golden_ratio = 1.61803398875f;
        const int texture_size = 4;  // Small solid color texture

        // Initialize plane groupings
        m_pathfinding_plane_mesh_ids.resize(plane_sizes.size());

        size_t mesh_idx = 0;
        for (size_t plane_idx = 0; plane_idx < plane_sizes.size(); plane_idx++)
        {
            for (uint32_t trap_idx = 0; trap_idx < plane_sizes[plane_idx]; trap_idx++)
            {
                if (mesh_idx >= pathfinding_meshes.size()) break;

                const auto& mesh = pathfinding_meshes[mesh_idx];
                int mesh_id = m_mesh_manager->AddCustomMesh(mesh, pixel_shader_type);

                // Calculate hue using golden ratio for distinct colors (by plane for consistent plane colors)
                float hue = fmodf(plane_idx * golden_ratio, 1.0f);

                // HSV to RGB conversion (s=0.7, v=0.9)
                float s = 0.7f, v = 0.9f;
                float c = v * s;
                float x = c * (1.0f - fabsf(fmodf(hue * 6.0f, 2.0f) - 1.0f));
                float m = v - c;
                float r, g, b;
                int hi = (int)(hue * 6.0f);
                switch (hi % 6) {
                    case 0: r = c; g = x; b = 0; break;
                    case 1: r = x; g = c; b = 0; break;
                    case 2: r = 0; g = c; b = x; break;
                    case 3: r = 0; g = x; b = c; break;
                    case 4: r = x; g = 0; b = c; break;
                    default: r = c; g = 0; b = x; break;
                }
                r += m; g += m; b += m;

                // Create solid color texture data (RGBA format)
                std::vector<uint8_t> texture_data(texture_size * texture_size * 4);
                for (int p = 0; p < texture_size * texture_size; p++) {
                    texture_data[p * 4 + 0] = static_cast<uint8_t>(r * 255);
                    texture_data[p * 4 + 1] = static_cast<uint8_t>(g * 255);
                    texture_data[p * 4 + 2] = static_cast<uint8_t>(b * 255);
                    texture_data[p * 4 + 3] = 180;  // Semi-transparent
                }

                // Create texture and assign to mesh
                int texture_id = m_texture_manager->AddTexture(
                    texture_data.data(), texture_size, texture_size,
                    DXGI_FORMAT_R8G8B8A8_UNORM, 9999000 + static_cast<int>(mesh_idx));

                m_mesh_manager->SetTexturesForMesh(mesh_id, { m_texture_manager->GetTexture(texture_id) }, 3);

                PerObjectCB meshPerObjectData;
                meshPerObjectData.num_uv_texture_pairs = 1;
                meshPerObjectData.blend_flags[0][0] = 8;  // Alpha blend
                m_mesh_manager->UpdateMeshPerObjectData(mesh_id, meshPerObjectData);

                SetMeshShouldRender(mesh_id, false); // don't render with props
                m_pathfinding_mesh_ids.push_back(mesh_id);
                m_pathfinding_plane_mesh_ids[plane_idx].push_back(mesh_id);
                should_render_pathfinding_mesh_id.insert({ mesh_id, true });

                mesh_idx++;
            }
        }
    }

    void SetPathfindingMeshIdShouldRender(int mesh_id, bool should_render) {
        auto it = should_render_pathfinding_mesh_id.find(mesh_id);
        if (it != should_render_pathfinding_mesh_id.end()) {
            it->second = should_render;
        }
    }

    bool GetPathfindingMeshIdShouldRender(int mesh_id) {
        auto it = should_render_pathfinding_mesh_id.find(mesh_id);
        if (it != should_render_pathfinding_mesh_id.end()) {
            return it->second;
        }
        return false;
    }

    std::vector<int>& GetPathfindingMeshIds() { return m_pathfinding_mesh_ids; }
    std::vector<std::vector<int>>& GetPathfindingPlaneMeshIds() { return m_pathfinding_plane_mesh_ids; }

    void SetPathfindingHeightOffset(float offset) { m_pathfinding_height_offset = offset; }
    float GetPathfindingHeightOffset() { return m_pathfinding_height_offset; }

    void UpdatePathfindingMeshHeights(float height_offset, Terrain* terrain,
        const std::vector<PathfindingTrapezoid>& trapezoids)
    {
        if (m_pathfinding_mesh_ids.size() != trapezoids.size()) return;

        m_pathfinding_height_offset = height_offset;

        for (size_t i = 0; i < m_pathfinding_mesh_ids.size(); i++)
        {
            const auto& trap = trapezoids[i];
            int mesh_id = m_pathfinding_mesh_ids[i];

            // Recalculate heights with new offset
            float height_tl = terrain->get_height_at(trap.xtl, trap.yt) + height_offset;
            float height_tr = terrain->get_height_at(trap.xtr, trap.yt) + height_offset;
            float height_bl = terrain->get_height_at(trap.xbl, trap.yb) + height_offset;
            float height_br = terrain->get_height_at(trap.xbr, trap.yb) + height_offset;

            // Update mesh vertices
            std::vector<GWVertex> vertices;
            XMFLOAT3 normal(0.0f, 1.0f, 0.0f);
            XMFLOAT2 tex00(0.0f, 0.0f), tex10(1.0f, 0.0f), tex01(0.0f, 1.0f), tex11(1.0f, 1.0f);

            vertices.push_back(GWVertex(XMFLOAT3(trap.xtl, height_tl, trap.yt), normal, tex00));
            vertices.push_back(GWVertex(XMFLOAT3(trap.xtr, height_tr, trap.yt), normal, tex10));
            vertices.push_back(GWVertex(XMFLOAT3(trap.xbr, height_br, trap.yb), normal, tex11));
            vertices.push_back(GWVertex(XMFLOAT3(trap.xbl, height_bl, trap.yb), normal, tex01));

            m_mesh_manager->UpdateMeshVertices(mesh_id, vertices);
        }
    }

    PerCameraCB GetPerCameraCB() { return m_per_camera_cb_data; }
    void SetPerCameraCB(const PerCameraCB& per_camera_cb_data) { m_per_camera_cb_data = per_camera_cb_data; }
    void UploadRenderCamera(const PerCameraCB& data) {
        m_per_camera_cb_data=data;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(m_deviceContext->Map(m_per_camera_cb.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped))) {
            memcpy(mapped.pData,&data,sizeof(data)); m_deviceContext->Unmap(m_per_camera_cb.Get(),0);
        }
        m_deviceContext->VSSetConstantBuffers(2,1,m_per_camera_cb.GetAddressOf());
        m_deviceContext->PSSetConstantBuffers(2,1,m_per_camera_cb.GetAddressOf());
    }

    void Update(const double dt_seconds)
    {
        static double time_elapsed = 0;
        time_elapsed += dt_seconds;
        // The shaders' clock (water, shore, sky, clouds): a replay's own timeline when one is set, so a
        // paused replay is a still frame and the playback speed applies; real time otherwise.
        const double shader_time = m_replayTimelineSeconds >= 0.0 ? m_replayTimelineSeconds : time_elapsed;

        if (!m_disableMovementInput)
        {
            const float kbdMul = GuiGlobalConstants::ClampReplayCameraSensitivityMultiplier(
                GuiGlobalConstants::replay_camera_keyboard_speed_multiplier);
            const auto& hk = ReplayHotkeys::Get();
            UINT vkFwd   = ReplayHotkeys::ImGuiKeyToVK(hk.camForward);
            UINT vkBack  = ReplayHotkeys::ImGuiKeyToVK(hk.camBackward);
            UINT vkLeft  = ReplayHotkeys::ImGuiKeyToVK(hk.camStrafeLeft);
            UINT vkRight = ReplayHotkeys::ImGuiKeyToVK(hk.camStrafeRight);

            // Walk
            if (vkFwd   && m_input_manager->IsKeyDown(vkFwd))
                m_user_camera->Walk(WalkDirection::Forward, dt_seconds, kbdMul);
            if (vkBack  && m_input_manager->IsKeyDown(vkBack))
                m_user_camera->Walk(WalkDirection::Backward, dt_seconds, kbdMul);

            // Strafe
            if (vkLeft  && m_input_manager->IsKeyDown(vkLeft))
                m_user_camera->Strafe(StrafeDirection::Left, dt_seconds, kbdMul);
            if (vkRight && m_input_manager->IsKeyDown(vkRight))
                m_user_camera->Strafe(StrafeDirection::Right, dt_seconds, kbdMul);
        }

        if (m_cameraGroundClearance >= 0.0f)
        {
            const XMFLOAT3 p = m_user_camera->GetPosition3f();
            float ground = 0.0f;
            if (TryGetGroundHeight(p.x, p.z, ground) && p.y < ground + m_cameraGroundClearance)
                m_user_camera->SetPosition(p.x, ground + m_cameraGroundClearance, p.z);
        }

        m_user_camera->Update(dt_seconds);

        // Center sky around camera (not height, only x and z, leave height as is)
        const auto sky_cb_opt = m_mesh_manager->GetMeshPerObjectData(m_sky_mesh_id);
        if (sky_cb_opt.has_value()) {
            auto sky_per_object_data = sky_cb_opt.value();

            DirectX::XMFLOAT4X4 sky_world_matrix;
            DirectX::XMStoreFloat4x4(&sky_world_matrix, DirectX::XMMatrixTranslation(m_user_camera->GetPosition3f().x, m_sky_height, m_user_camera->GetPosition3f().z));
            sky_per_object_data.world = sky_world_matrix;
            m_mesh_manager->UpdateMeshPerObjectData(m_sky_mesh_id, sky_per_object_data);
        }

        //const auto clouds_cb_opt = m_mesh_manager->GetMeshPerObjectData(m_clouds_mesh_id);
        //if (clouds_cb_opt.has_value()) {
        //    auto clouds_per_object_data = clouds_cb_opt.value();

        //    DirectX::XMFLOAT4X4 clouds_world_matrix;
        //    DirectX::XMStoreFloat4x4(&clouds_world_matrix, DirectX::XMMatrixTranslation(clouds_per_object_data.world._41, clouds_per_object_data.world._42, clouds_per_object_data.world._43));
        //    clouds_per_object_data.world = clouds_world_matrix;
        //    m_mesh_manager->UpdateMeshPerObjectData(m_clouds_mesh_id, clouds_per_object_data);
        //}

        const auto water_cb_opt = m_mesh_manager->GetMeshPerObjectData(m_water_mesh_id);
        if (water_cb_opt.has_value()) {
            auto water_per_object_data = water_cb_opt.value();

            DirectX::XMFLOAT4X4 water_world_matrix;
            DirectX::XMStoreFloat4x4(&water_world_matrix, DirectX::XMMatrixTranslation(water_per_object_data.world._41, m_water_level, water_per_object_data.world._43));
            water_per_object_data.world = water_world_matrix;
            m_mesh_manager->UpdateMeshPerObjectData(m_water_mesh_id, water_per_object_data);
        }

        // Update per frame CB
        PerFrameCB frameCB;
        frameCB.directionalLight = m_directionalLight;
        frameCB.time_elapsed = shader_time;
        frameCB.fog_color_rgb[0] = m_clear_color.x;
        frameCB.fog_color_rgb[1] = m_clear_color.y;
        frameCB.fog_color_rgb[2] = m_clear_color.z;
        frameCB.fog_start = m_fog_start;
        frameCB.fog_end = m_fog_end;
        frameCB.fog_start_y = m_fog_start_y;
        frameCB.fog_end_y = m_fog_end_y;
        frameCB.should_render_flags = 0;
        frameCB.should_render_flags = frameCB.should_render_flags | (m_should_render_shadows);
        frameCB.should_render_flags = frameCB.should_render_flags | (GetShouldRenderWaterReflectionEffective() << 1);
        frameCB.should_render_flags = frameCB.should_render_flags | (m_should_render_fog << 2);
        frameCB.should_render_flags = frameCB.should_render_flags | (m_should_render_shadows_for_models << 3);
        frameCB.should_render_flags = frameCB.should_render_flags | (static_cast<uint32_t>(m_prop_modulate_2x) << 4);
        // Bit 5: the map light mode, straight off the one persisted setting rather than a copy
        // held here, so it can never go stale against the panel. Set = Classic.
        frameCB.should_render_flags = frameCB.should_render_flags |
            (static_cast<uint32_t>(GuiGlobalConstants::IsClassicMapLight() ? 1u : 0u) << 5);
        frameCB.should_render_flags |= (static_cast<uint32_t>(m_natural_map_light) << 6);
        frameCB.map_light_gain = m_map_light_gain_in_use;
        m_last_time_elapsed = shader_time;


        // Update the per frame constant buffer
        D3D11_MAPPED_SUBRESOURCE mappedResourceFrame;
        ZeroMemory(&mappedResourceFrame, sizeof(D3D11_MAPPED_SUBRESOURCE));
        m_deviceContext->Map(m_per_frame_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mappedResourceFrame);
        memcpy(mappedResourceFrame.pData, &frameCB, sizeof(PerFrameCB));
        m_deviceContext->Unmap(m_per_frame_cb.Get(), 0);

        // Update per sky CB (only used by sky PS)
        D3D11_MAPPED_SUBRESOURCE mappedResourceSky{};
        m_deviceContext->Map(m_per_sky_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mappedResourceSky);
        memcpy(mappedResourceSky.pData, &m_per_sky_cb_data, sizeof(PerSkyCB));
        m_deviceContext->Unmap(m_per_sky_cb.Get(), 0);

        // Update camera CB - use override if active (model viewer mode)
        if (m_cameraOverrideActive)
        {
            XMStoreFloat4x4(&m_per_camera_cb_data.view, XMMatrixTranspose(XMLoadFloat4x4(&m_cameraOverrideView)));
            XMStoreFloat4x4(&m_per_camera_cb_data.projection, XMMatrixTranspose(XMLoadFloat4x4(&m_cameraOverrideProj)));
            m_per_camera_cb_data.position = m_cameraOverridePos;
        }
        else
        {
            XMStoreFloat4x4(&m_per_camera_cb_data.view, XMMatrixTranspose(m_user_camera->GetView()));
            XMStoreFloat4x4(&m_per_camera_cb_data.projection, XMMatrixTranspose(m_user_camera->GetProj()));
            XMStoreFloat3(&m_per_camera_cb_data.position, m_user_camera->GetPosition());
        }

        D3D11_MAPPED_SUBRESOURCE mappedResource;
        ZeroMemory(&mappedResource, sizeof(D3D11_MAPPED_SUBRESOURCE));
        m_deviceContext->Map(m_per_camera_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mappedResource);
        memcpy(mappedResource.pData, &m_per_camera_cb_data, sizeof(PerCameraCB));
        m_deviceContext->Unmap(m_per_camera_cb.Get(), 0);

        m_mesh_manager->Update(time_elapsed);

        for (auto& ap : m_animated_props)
        {
            if (!ap.active || !ap.controller)
                continue;
            if (ap.doorType == 0)
            {
                // A looping background prop (trees, the Druid's Isle ambient prop): its pose is a
                // function of the replay's clock. Props driven by events (paused, or playing once)
                // keep their own controller.
                const size_t seg = ap.controller->GetCurrentSegmentIndex();
                if (m_replayTimelineSeconds >= 0.0 && ap.clip && ap.controller->IsPlaying() &&
                    ap.controller->IsLooping() && seg < ap.clip->animationSegments.size() &&
                    ap.clip->animationSegments[seg].endTime > ap.clip->animationSegments[seg].startTime)
                {
                    const auto& s = ap.clip->animationSegments[seg];
                    const double span = static_cast<double>(s.endTime - s.startTime);
                    const double phase = std::fmod(m_replayTimelineSeconds * 100000.0, span);
                    ap.controller->SetTime(static_cast<float>(s.startTime + phase));
                }
                else
                    ap.controller->Update(static_cast<float>(dt_seconds) * m_replayPlaybackSpeed);
            }

            const auto& srcMatrices = ap.controller->GetBoneMatrices();

            if (ap.proceduralGrow)
            {
                float p = std::clamp(ap.growProgress, 0.0f, 1.0f);
                float s = p * ap.growLengthScale;
                float sx = (ap.growAxis == 0) ? s : 1.0f;
                float sy = (ap.growAxis == 1) ? s : 1.0f;
                float sz = (ap.growAxis == 2) ? s : 1.0f;
                const XMFLOAT3& a = ap.growAnchor;
                XMMATRIX baseS = XMMatrixTranslation(-a.x, -a.y, -a.z)
                               * XMMatrixScaling(sx, sy, sz)
                               * XMMatrixTranslation(a.x, a.y, a.z);
                size_t n = std::max<size_t>(srcMatrices.size(), 1);
                std::vector<XMFLOAT4X4> mats(n);
                bool perBone = !ap.growBoneNormPos.empty();
                for (size_t b = 0; b < n; b++)
                {
                    if (perBone && b < ap.growBoneNormPos.size())
                    {
                        float t = ap.growBoneNormPos[b];
                        if (t < 0.0f)
                        {
                            // Excluded from the grow (detached decoration): hold bind pose.
                            XMStoreFloat4x4(&mats[b], XMMatrixIdentity());
                            continue;
                        }
                        float archY = ap.growArchHeight * sinf(3.14159265f * t) * p;
                        XMStoreFloat4x4(&mats[b], baseS * XMMatrixTranslation(0.0f, archY, 0.0f));
                    }
                    else
                    {
                        XMStoreFloat4x4(&mats[b], baseS);
                    }
                }
                for (auto& mesh : ap.meshes)
                {
                    if (mesh)
                        mesh->UpdateBoneMatrices(m_deviceContext, mats);
                }
            }
            else if (ap.proceduralHinge)
            {
                // Swing angle from the door's open progress (0 closed -> 1 open).
                float nt = ap.controller->GetNormalizedTime();
                nt = std::clamp(nt, 0.0f, 1.0f);
                float theta = nt * ap.hingeMaxAngle;

                auto mats = srcMatrices;
                size_t need = std::max<size_t>(mats.size(),
                    static_cast<size_t>(ap.hingeRightSlot) + 1);
                if (mats.size() < need) mats.resize(need);

                // Static frame slot.
                XMStoreFloat4x4(&mats[ap.hingeStaticSlot], XMMatrixIdentity());

                // Left leaf: rotate +theta about a vertical axis through its hinge.
                // Right leaf: rotate -theta about its own hinge (mirror). Row-vector
                // convention: v * T(-p) * RotY * T(p).
                {
                    const XMFLOAT3& Lp = ap.hingeLeftPivot;
                    XMMATRIX L = XMMatrixTranslation(-Lp.x, -Lp.y, -Lp.z)
                               * XMMatrixRotationY(theta)
                               * XMMatrixTranslation(Lp.x, Lp.y, Lp.z);
                    XMStoreFloat4x4(&mats[ap.hingeLeftSlot], L);

                    const XMFLOAT3& Rp = ap.hingeRightPivot;
                    XMMATRIX Rm = XMMatrixTranslation(-Rp.x, -Rp.y, -Rp.z)
                                * XMMatrixRotationY(-theta)
                                * XMMatrixTranslation(Rp.x, Rp.y, Rp.z);
                    XMStoreFloat4x4(&mats[ap.hingeRightSlot], Rm);
                }

                for (auto& mesh : ap.meshes)
                {
                    if (mesh)
                        mesh->UpdateBoneMatrices(m_deviceContext, mats);
                }
            }
            else if (!ap.mirrorBonePairs.empty())
            {
                auto mirrored = srcMatrices;
                size_t maxNeeded = mirrored.size();
                for (const auto& [src, dst] : ap.mirrorBonePairs)
                    maxNeeded = std::max(maxNeeded, static_cast<size_t>(dst) + 1);
                mirrored.resize(maxNeeded);
                for (size_t k = srcMatrices.size(); k < maxNeeded; k++)
                    XMStoreFloat4x4(&mirrored[k], XMMatrixIdentity());

                // Reflection about the plane x = mirrorPlaneX (row-vector convention):
                // v * Scale(-1,1,1) * Translate(2c,0,0) maps x -> 2c - x. R is its own
                // inverse, so a mirrored bone transform is R * M * R.
                XMMATRIX R = XMMatrixScaling(-1.0f, 1.0f, 1.0f) *
                             XMMatrixTranslation(2.0f * ap.mirrorPlaneX, 0.0f, 0.0f);
                for (const auto& [srcIdx, dstIdx] : ap.mirrorBonePairs)
                {
                    if (static_cast<size_t>(srcIdx) < srcMatrices.size())
                    {
                        XMMATRIX m = XMLoadFloat4x4(&mirrored[srcIdx]);
                        XMStoreFloat4x4(&mirrored[dstIdx], R * m * R);
                    }
                }
                for (auto& mesh : ap.meshes)
                {
                    if (mesh)
                        mesh->UpdateBoneMatrices(m_deviceContext, mirrored);
                }
            }
            else
            {
                for (auto& mesh : ap.meshes)
                {
                    if (mesh)
                        mesh->UpdateBoneMatrices(m_deviceContext, srcMatrices);
                }
            }
        }
    }

    // The world pass, bracketed by the map light gain. Everything the user sees as "the map" is
    // drawn inside RenderWorld; the bracket guarantees the gain cannot leak into a later pass.
    void Render(ID3D11RenderTargetView* render_target_view, ID3D11RenderTargetView* picking_render_target, ID3D11DepthStencilView* depth_stencil_view)
    {
        const float gain = m_map_light_gain;
        if (gain != 1.0f)
        {
            m_map_light_gain_in_use = gain;
            RefreshPerFrameCB(m_last_time_elapsed);
        }

        RenderWorld(render_target_view, picking_render_target, depth_stencil_view);

        if (gain != 1.0f)
        {
            m_map_light_gain_in_use = 1.0f;
            RefreshPerFrameCB(m_last_time_elapsed);
        }
    }

    void RenderWorld(ID3D11RenderTargetView* render_target_view, ID3D11RenderTargetView* picking_render_target, ID3D11DepthStencilView* depth_stencil_view)
    {
        BindRegularVertexShader();
        m_deviceContext->OMSetRenderTargets(1, &render_target_view, depth_stencil_view);
        m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Enabled);

        // Render sky before anything else
        if (m_sky_mesh_id >= 0 && m_should_render_sky) {

            m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Disabled);
            m_mesh_manager->RenderMesh(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
                m_stencil_state_manager.get(), m_user_camera->GetPosition3f(), m_lod_quality, m_sky_mesh_id);

            // Reenable depth write.
            m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Enabled);
        }

        // Render Clouds
        if (m_clouds_mesh_id >= 0 && m_should_render_sky) {
            m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Disabled);
            m_mesh_manager->RenderMesh(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
                m_stencil_state_manager.get(), m_user_camera->GetPosition3f(), m_lod_quality, m_clouds_mesh_id);
            m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Enabled);
        }

        // The backdrop (SetBackgroundMeshIds): over the sky, under everything else.
        if (!m_background_mesh_ids.empty()) {
            m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Disabled);
            for (const int mesh_id : m_background_mesh_ids) {
                m_mesh_manager->RenderMesh(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
                    m_stencil_state_manager.get(), m_user_camera->GetPosition3f(), m_lod_quality, mesh_id);
            }
            m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Enabled);
        }

        // picking_render_target can be null when writing to the offscreen buffer where picking isn't needed.
        if (picking_render_target) {
            ID3D11RenderTargetView* multipleRenderTargets[] = { render_target_view, picking_render_target };
            m_deviceContext->OMSetRenderTargets(2, multipleRenderTargets, depth_stencil_view);
        }

        if (m_terrain_mesh_id) {
            m_mesh_manager->RenderMesh(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
                m_stencil_state_manager.get(), m_user_camera->GetPosition3f(), m_lod_quality, m_terrain_mesh_id);
        }

        m_mesh_manager->SetViewProjMatrix(m_user_camera->GetView() * m_user_camera->GetProj());

        if (m_should_use_picking_shader_for_models) {
            m_deviceContext->OMSetRenderTargets(1, &render_target_view, depth_stencil_view);

            m_mesh_manager->Render(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
                m_stencil_state_manager.get(), m_user_camera->GetPosition3f(), m_lod_quality, RenderSelectionState::OpaqueOnly, true,
                true, PixelShaderType::PickingShader, true, PixelShaderType::PickingShader, m_wireframe_mode);
        }
        else {
            m_mesh_manager->Render(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
                m_stencil_state_manager.get(), m_user_camera->GetPosition3f(), m_lod_quality, RenderSelectionState::OpaqueOnly, true,
                false, PixelShaderType::OldModel, false, PixelShaderType::NewModel, m_wireframe_mode);
        }

        RenderAnimatedProps(render_target_view, depth_stencil_view);

        if (!m_water_drawn_by_host)
            DrawWaterAndShore(render_target_view, depth_stencil_view);

        // Render pathfinding trapezoids
        if (m_pathfinding_mesh_ids.size() > 0 && m_should_render_pathfinding) {
            m_deviceContext->OMSetRenderTargets(1, &render_target_view, depth_stencil_view);
            for (auto& mesh_id : m_pathfinding_mesh_ids) {
                const auto it = should_render_pathfinding_mesh_id.find(mesh_id);
                if (it != should_render_pathfinding_mesh_id.end() && it->second) {
                    m_mesh_manager->RenderMesh(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
                        m_stencil_state_manager.get(), m_user_camera->GetPosition3f(), m_lod_quality, mesh_id);
                }
            }
        }

        if (m_should_use_picking_shader_for_models) {
            m_deviceContext->OMSetRenderTargets(1, &render_target_view, depth_stencil_view);
            m_mesh_manager->Render(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
                m_stencil_state_manager.get(), m_user_camera->GetPosition3f(), m_lod_quality, RenderSelectionState::TransparentOnly, true,
                true, PixelShaderType::PickingShader, true, PixelShaderType::PickingShader, m_wireframe_mode);
        }
        else {
            if (picking_render_target) {
                ID3D11RenderTargetView* multipleRenderTargets[] = { render_target_view, picking_render_target };
                m_deviceContext->OMSetRenderTargets(2, multipleRenderTargets, depth_stencil_view);
            }

            m_mesh_manager->Render(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
                m_stencil_state_manager.get(), m_user_camera->GetPosition3f(), m_lod_quality, RenderSelectionState::TransparentOnly, true,
                false, PixelShaderType::OldModel, false, PixelShaderType::NewModel, m_wireframe_mode);
        }

        // The host's world overlay (SetWorldOverlay), last: over every surface of the world.
        if (m_world_overlay) {
            m_deviceContext->OMSetRenderTargets(1, &render_target_view, depth_stencil_view);
            m_world_overlay(m_deviceContext);
            // What the next draws take for granted (the mesh manager remembers the topology).
            m_deviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            BindRegularVertexShader();
            m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Enabled);
            m_blend_state_manager->SetBlendState(BlendState::AlphaBlend);
        }
    }

    // A WORLD OVERLAY: a draw the host adds at the very end of the world pass - after the props,
    // the animated props, the water and every transparent surface - with the world's render target
    // and depth buffer bound and this frame's camera already in its constant buffer (b2). It sets
    // whatever state it needs and must put back any sampler it changes; the renderer restores the
    // topology, the regular vertex shader, the depth state and the blend state after it. Empty: none.
    void SetWorldOverlay(std::function<void(ID3D11DeviceContext*)> overlay) { m_world_overlay = std::move(overlay); }

    // THE WATER, drawn by the host AFTER its characters.
    //
    // The water is alpha blended (its alpha is the client's (1 - pattern.w)(1 - fresnel) term),
    // but it writes depth. Drawn inside Render(), before the characters the replay draws after
    // the whole world, it put its depth over every submerged leg and the character was cut off
    // at the surface. The client draws it over the characters: what is under the surface shows
    // through, tinted by the absorption colour, with the reflection on top. A host that draws
    // characters sets this before Render() (the water and the shore foam are then skipped
    // there), clears it after, and calls RenderWater once its characters are in the frame.
    void SetWaterDrawnByHost(bool drawn_by_host) { m_water_drawn_by_host = drawn_by_host; }

    // The character passes bind programs and buffers of their own, so this rebinds everything
    // the water's program reads, as RenderAnimatedPropGlow does.
    void RenderWater(ID3D11RenderTargetView* render_target_view, ID3D11DepthStencilView* depth_stencil_view)
    {
        RefreshPerFrameCB(m_last_time_elapsed);
        m_deviceContext->VSSetConstantBuffers(PER_FRAME_CB_SLOT, 1, m_per_frame_cb.GetAddressOf());
        m_deviceContext->VSSetConstantBuffers(PER_CAMERA_CB_SLOT, 1, m_per_camera_cb.GetAddressOf());
        m_deviceContext->VSSetConstantBuffers(PER_TERRAIN_CB_SLOT, 1, m_per_terrain_cb.GetAddressOf());
        m_deviceContext->PSSetConstantBuffers(PER_FRAME_CB_SLOT, 1, m_per_frame_cb.GetAddressOf());
        m_deviceContext->PSSetConstantBuffers(PER_CAMERA_CB_SLOT, 1, m_per_camera_cb.GetAddressOf());
        m_deviceContext->PSSetConstantBuffers(PER_TERRAIN_CB_SLOT, 1, m_per_terrain_cb.GetAddressOf());
        m_deviceContext->PSSetConstantBuffers(PER_SKY_CB_SLOT, 1, m_per_sky_cb.GetAddressOf());
        m_mesh_manager->BindPerObjectCB();
        BindRegularVertexShader();
        m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Enabled);

        DrawWaterAndShore(render_target_view, depth_stencil_view);

        m_deviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_blend_state_manager->SetBlendState(BlendState::AlphaBlend);
    }

    void RenderForReflection(ID3D11RenderTargetView* render_target_view, ID3D11DepthStencilView* depth_stencil_view)
    {
        BindRegularVertexShader();
        m_deviceContext->OMSetRenderTargets(1, &render_target_view, depth_stencil_view);
        m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Enabled);

        // Render sky before anything else
        if (m_sky_mesh_id >= 0 && m_should_render_sky) {

            m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Disabled);
            m_mesh_manager->RenderMesh(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
                m_stencil_state_manager.get(), m_user_camera->GetPosition3f(), m_lod_quality, m_sky_mesh_id);

            // Reenable depth write.
            m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Enabled);
        }

        // Render Clouds
        if (m_clouds_mesh_id >= 0 && m_should_render_sky) {
            m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Disabled);
            m_mesh_manager->RenderMesh(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
                m_stencil_state_manager.get(), m_user_camera->GetPosition3f(), m_lod_quality, m_clouds_mesh_id);
            m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Enabled);
        }

        if (m_terrain_mesh_id) {
            m_mesh_manager->RenderMesh(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
                m_stencil_state_manager.get(), m_user_camera->GetPosition3f(), m_lod_quality, m_terrain_mesh_id, RenderSelectionState::All, true, 
                true, PixelShaderType::TerrainReflectionTexturedWithShadows);
        }

        m_mesh_manager->Render(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
            m_stencil_state_manager.get(), m_user_camera->GetPosition3f(), m_lod_quality, RenderSelectionState::All, true,
            true, PixelShaderType::OldModelReflection, true, PixelShaderType::NewModelReflection);
    }

    void RenderForShadowMap(ID3D11DepthStencilView* depth_stencil_view)
    {
        BindRegularVertexShader();
        m_deviceContext->OMSetRenderTargets(0, nullptr, depth_stencil_view);
        m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Enabled);

        if (m_terrain_mesh_id) {
            m_mesh_manager->RenderMesh(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
                m_stencil_state_manager.get(), m_user_camera->GetPosition3f(), m_lod_quality, m_terrain_mesh_id, 
                RenderSelectionState::All, true, true, PixelShaderType::TerrainShadowMap);
        }

        m_mesh_manager->Render(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
            m_stencil_state_manager.get(), m_user_camera->GetPosition3f(), m_lod_quality, 
            RenderSelectionState::All, true, true, PixelShaderType::OldModelShadowMap, true, PixelShaderType::NewModelShadowMap);
    }

    void AddBox(float x, float y, float z, float size,
        CheckerboardTexture::ColorChoice color_choice1 = CheckerboardTexture::ColorChoice::White,
        CheckerboardTexture::ColorChoice color_choice2 = CheckerboardTexture::ColorChoice::Silver)
    {
        auto mesh_id = m_mesh_manager->AddBox({ size, size, size });
        extra_mesh_ids.push_back(mesh_id);

        DirectX::XMFLOAT4X4 meshWorldMatrix;
        DirectX::XMStoreFloat4x4(&meshWorldMatrix, DirectX::XMMatrixTranslation(x, y, z));
        PerObjectCB meshPerObjectData;
        meshPerObjectData.world = meshWorldMatrix;
        meshPerObjectData.num_uv_texture_pairs = 1;
        m_mesh_manager->UpdateMeshPerObjectData(mesh_id, meshPerObjectData);

        int texture_tile_size = 96;
        int texture_width = texture_tile_size * 2;
        int texture_height = texture_tile_size * 2;
        CheckerboardTexture checkerboard_texture(texture_width, texture_height, texture_tile_size, color_choice1, color_choice2);
        const auto checkered_tex_id =
            m_texture_manager->AddTexture((void*)checkerboard_texture.getData().data(), texture_width,
                texture_height, DXGI_FORMAT_R8G8B8A8_UNORM, 3214972 + (int)color_choice1 * 20 + (int)color_choice2);

        m_mesh_manager->SetTexturesForMesh(mesh_id, { m_texture_manager->GetTexture(checkered_tex_id) }, 3);
    }

    void AddTriangle3D(const Vertex3& a, const Vertex3& b, const Vertex3& c, float height,
        CheckerboardTexture::ColorChoice color_choice1 = CheckerboardTexture::ColorChoice::White,
        CheckerboardTexture::ColorChoice color_choice2 = CheckerboardTexture::ColorChoice::Silver)
    {
        auto mesh_id = m_mesh_manager->AddTriangle3D(a, b, c, height);
        extra_mesh_ids.push_back(mesh_id);

        PerObjectCB meshPerObjectData;
        meshPerObjectData.num_uv_texture_pairs = 1;
        meshPerObjectData.blend_flags[0][0] = 8;
        m_mesh_manager->UpdateMeshPerObjectData(mesh_id, meshPerObjectData);

        int texture_tile_size = 96;
        int texture_width = texture_tile_size * 2;
        int texture_height = texture_tile_size * 2;
        CheckerboardTexture checkerboard_texture(texture_width, texture_height, texture_tile_size, color_choice1, color_choice2);
        const auto checkered_tex_id =
            m_texture_manager->AddTexture((void*)checkerboard_texture.getData().data(), texture_width,
                texture_height, DXGI_FORMAT_R8G8B8A8_UNORM, 3214972 + (int)color_choice1 * 20 + (int)color_choice2);

        m_mesh_manager->SetTexturesForMesh(mesh_id, { m_texture_manager->GetTexture(checkered_tex_id) }, 3);
    }

    void AddTrapezoid3D(const Vertex3& a, const Vertex3& b, const Vertex3& c, const Vertex3& d, float height,
        CheckerboardTexture::ColorChoice color_choice1 = CheckerboardTexture::ColorChoice::White,
        CheckerboardTexture::ColorChoice color_choice2 = CheckerboardTexture::ColorChoice::Silver)
    {
        auto mesh_id = m_mesh_manager->AddTrapezoid3D(a, b, c, d, height);
        extra_mesh_ids.push_back(mesh_id);

        PerObjectCB meshPerObjectData;
        meshPerObjectData.num_uv_texture_pairs = 1;
        m_mesh_manager->UpdateMeshPerObjectData(mesh_id, meshPerObjectData);

        int texture_tile_size = 96;
        int texture_width = texture_tile_size * 2;
        int texture_height = texture_tile_size * 2;
        CheckerboardTexture checkerboard_texture(texture_width, texture_height, texture_tile_size, color_choice1, color_choice2);
        const auto checkered_tex_id =
            m_texture_manager->AddTexture((void*)checkerboard_texture.getData().data(), texture_width,
                texture_height, DXGI_FORMAT_R8G8B8A8_UNORM, 3214972 + (int)color_choice1 * 20 + (int)color_choice2);

        m_mesh_manager->SetTexturesForMesh(mesh_id, { m_texture_manager->GetTexture(checkered_tex_id) }, 3);
    }

    // Skinned rendering methods for animated models
    void BindSkinnedVertexShader()
    {
        if (m_skinned_vertex_shader)
        {
            m_skinned_vertex_shader->Bind();
        }
    }

    void BindRegularVertexShader()
    {
        if (m_vertex_shader)
        {
            m_deviceContext->VSSetShader(m_vertex_shader->GetShader(), nullptr, 0);
            m_deviceContext->IASetInputLayout(m_vertex_shader->GetInputLayout());
        }
    }

    /**
     * @brief Binds the model pixel shader and samplers for skinned mesh rendering.
     *
     * @param useNewModel If true, use NewModel shader; otherwise use OldModel shader.
     */
    void BindModelPixelShader(bool useNewModel = false)
    {
        auto shaderType = useNewModel ? PixelShaderType::NewModel : PixelShaderType::OldModel;
        auto it = m_pixel_shaders.find(shaderType);
        if (it != m_pixel_shaders.end() && it->second)
        {
            m_deviceContext->PSSetShader(it->second->GetShader(), nullptr, 0);
            m_deviceContext->PSSetSamplers(0, 1, it->second->GetSamplerState());
            m_deviceContext->PSSetSamplers(1, 1, it->second->GetSamplerStateShadow());
        }
    }

    void UpdateBoneMatrices(const XMFLOAT4X4* matrices, size_t count)
    {
        if (m_skinned_vertex_shader)
        {
            m_skinned_vertex_shader->UpdateBoneMatrices(matrices, count);
        }
    }

    SkinnedVertexShader* GetSkinnedVertexShader() { return m_skinned_vertex_shader.get(); }

    void AddAnimatedProp(MapAnimatedProp prop)
    {
        // Reserve a generous capacity on the first add of a map so the vector never
        // reallocates while props are being placed. Several door/prop setup paths take
        // a reference (e.g. `auto& last = GetAnimatedProps().back()`) or cache a raw
        // index right after adding; a growth reallocation here would move the storage
        // and turn any such reference into a write-through-freed-memory heap corruption
        // (seen as a crash in ~MapAnimatedProp during a later reallocation). No GW map
        // has anywhere near this many animated props, so this fully avoids reallocation.
        if (m_animated_props.capacity() < 1024)
            m_animated_props.reserve(1024);
        for (int mid : prop.staticMeshIds)
            m_mesh_manager->SetMeshShouldRender(mid, false);
        prop.active = true;
        m_animated_props.push_back(std::move(prop));
    }

    std::vector<MapAnimatedProp>& GetAnimatedProps() { return m_animated_props; }

    void RefreshPerFrameCB(float time_elapsed = 0.f)
    {
        PerFrameCB frameCB;
        frameCB.directionalLight = m_directionalLight;
        frameCB.time_elapsed = time_elapsed;
        frameCB.fog_color_rgb[0] = m_clear_color.x;
        frameCB.fog_color_rgb[1] = m_clear_color.y;
        frameCB.fog_color_rgb[2] = m_clear_color.z;
        frameCB.fog_start = m_fog_start;
        frameCB.fog_end = m_fog_end;
        frameCB.fog_start_y = m_fog_start_y;
        frameCB.fog_end_y = m_fog_end_y;
        frameCB.should_render_flags = 0;
        frameCB.should_render_flags |= m_should_render_shadows;
        frameCB.should_render_flags |= (GetShouldRenderWaterReflectionEffective() << 1);
        frameCB.should_render_flags |= (m_should_render_fog << 2);
        frameCB.should_render_flags |= (m_should_render_shadows_for_models << 3);
        frameCB.should_render_flags |= (static_cast<uint32_t>(m_prop_modulate_2x) << 4);
        // Bit 5: the map light mode. Set = Classic. See PerFrameCB.h for the whole word.
        frameCB.should_render_flags |=
            (static_cast<uint32_t>(GuiGlobalConstants::IsClassicMapLight() ? 1u : 0u) << 5);
        frameCB.should_render_flags |= (static_cast<uint32_t>(m_natural_map_light) << 6);
        frameCB.map_light_gain = m_map_light_gain_in_use;

        D3D11_MAPPED_SUBRESOURCE mapped;
        ZeroMemory(&mapped, sizeof(mapped));
        m_deviceContext->Map(m_per_frame_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
        memcpy(mapped.pData, &frameCB, sizeof(PerFrameCB));
        m_deviceContext->Unmap(m_per_frame_cb.Get(), 0);
    }

    // Bone visualization helper - adds debug lines and spheres for bone hierarchy
    std::vector<int> AddBoneVisualization(const std::vector<XMFLOAT3>& bonePositions,
                                          const std::vector<int32_t>& boneParents,
                                          const XMFLOAT4& lineColor,
                                          const XMFLOAT4& jointColor,
                                          float jointRadius = 2.0f)
    {
        std::vector<int> meshIds;

        // Add spheres at each bone position (joints)
        for (size_t i = 0; i < bonePositions.size(); i++)
        {
            const auto& pos = bonePositions[i];

            // Add a small sphere at each joint
            int sphereId = m_mesh_manager->AddSphere(jointRadius, 8, 6, PixelShaderType::OldModel);
            if (sphereId >= 0)
            {
                // Position the sphere at the bone location and set its color
                m_mesh_manager->SetMeshPosition(sphereId, pos.x, pos.y, pos.z);
                m_mesh_manager->SetMeshColor(sphereId, jointColor);
                meshIds.push_back(sphereId);
            }
        }

        // Add lines connecting bones to their parents
        for (size_t i = 0; i < bonePositions.size(); i++)
        {
            int32_t parentIdx = (i < boneParents.size()) ? boneParents[i] : -1;
            if (parentIdx >= 0 && parentIdx < static_cast<int32_t>(bonePositions.size()))
            {
                const auto& childPos = bonePositions[i];
                const auto& parentPos = bonePositions[parentIdx];

                int lineId = m_mesh_manager->AddLine(parentPos, childPos, PixelShaderType::OldModel);
                if (lineId >= 0)
                {
                    // Set the line color
                    m_mesh_manager->SetMeshColor(lineId, lineColor);
                    meshIds.push_back(lineId);
                }
            }
        }

        return meshIds;
    }

    void RemoveBoneVisualization(const std::vector<int>& meshIds)
    {
        for (int id : meshIds)
        {
            m_mesh_manager->RemoveMesh(id);
        }
    }

private:
    // The water plane, then the shore foam that lies on it. The caller binds the vertex shader,
    // the constant buffers and the depth state.
    void DrawWaterAndShore(ID3D11RenderTargetView* render_target_view, ID3D11DepthStencilView* depth_stencil_view)
    {
        if (m_water_mesh_id) {
            m_deviceContext->OMSetRenderTargets(1, &render_target_view, depth_stencil_view);
            m_mesh_manager->RenderMesh(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
                m_stencil_state_manager.get(), m_user_camera->GetPosition3f(), m_lod_quality, m_water_mesh_id);
        }

        if (m_shore_mesh_ids.size() > 0 && m_should_render_shore_waves) {
            m_deviceContext->OMSetRenderTargets(1, &render_target_view, depth_stencil_view);
            // Blended strips that overlap (neighbours, and a strip folding over itself inside a bend):
            // writing depth, coplanar triangles fight. Depth test only.
            m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::EnabledNoWrite);
            for (auto& mesh_id : m_shore_mesh_ids) {
                const auto it = should_render_shore_mesh_id.find(mesh_id);
                if (it != should_render_shore_mesh_id.end() && it->second) {
                    m_mesh_manager->RenderMesh(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
                        m_stencil_state_manager.get(), m_user_camera->GetPosition3f(), m_lod_quality, mesh_id);
                }
            }
            m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Enabled);
        }
    }

    void InitializeWaterFresnelLUT()
    {
        if (m_water_fresnel_lut_srv)
        {
            return;
        }

        // GW builds this at runtime (MapWater_update_technique): 256x4 A8, rows identical.
        // byte(x) = clamp(255 / pow(1 + x/width, 8.0)).
        const UINT w = 256;
        const UINT h = 4;
        std::vector<uint8_t> pixels(w * h * 4, 0);

        for (UINT y = 0; y < h; ++y)
        {
            for (UINT x = 0; x < w; ++x)
            {
                const float u = static_cast<float>(x) / static_cast<float>(w);
                const float a = 1.0f / powf(1.0f + u, 8.0f);
                const float a255 = std::clamp(a * 255.0f, 0.0f, 255.0f);
                const uint8_t byte = static_cast<uint8_t>(a255 + 0.5f);
                const size_t idx = (static_cast<size_t>(y) * w + x) * 4;
                pixels[idx + 3] = byte; // alpha only (matches D3D9 A8 usage)
            }
        }

        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = w;
        desc.Height = h;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        D3D11_SUBRESOURCE_DATA init = {};
        init.pSysMem = pixels.data();
        init.SysMemPitch = w * 4;

        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
        HRESULT hr = m_device->CreateTexture2D(&desc, &init, tex.GetAddressOf());
        if (FAILED(hr))
        {
            OutputDebugStringA("InitializeWaterFresnelLUT: CreateTexture2D failed\n");
            return;
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc = {};
        srv_desc.Format = desc.Format;
        srv_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srv_desc.Texture2D.MipLevels = 1;

        hr = m_device->CreateShaderResourceView(tex.Get(), &srv_desc, m_water_fresnel_lut_srv.GetAddressOf());
        if (FAILED(hr))
        {
            OutputDebugStringA("InitializeWaterFresnelLUT: CreateShaderResourceView failed\n");
            return;
        }
    }

    static DirectX::XMFLOAT2 DecodeWaterFlowDirection(const EnvSubChunk7* wind_settings)
    {
        if (!wind_settings) {
            // Default chosen to match the common in-game diagonal flow, with +X east, +Z north.
            return DirectX::XMFLOAT2(0.70710677f, -0.70710677f);
        }

        // For water UV scrolling we only want a stable horizontal 2D direction.
        // In practice, using only wind_dir1 (yaw-like) matches GW water motion much better than
        // treating wind_dir0 as a pitch that can flip the sign via cos().
        constexpr float kByteDivisor = 255.0f;
        const float angle = static_cast<float>(wind_settings->wind_dir1) * (DirectX::XM_2PI / kByteDivisor);

        // Mirror east/west to match GW world-space orientation.
        const float x = static_cast<float>(-std::cos(angle));
        // Negate to account for GW's north/south axis orientation vs our XZ plane usage.
        const float y = static_cast<float>(-std::sin(angle));
        const float len_sq = x * x + y * y;
        if (len_sq < 1e-6f) {
            return DirectX::XMFLOAT2(0.70710677f, -0.70710677f);
        }

        const float inv_len = 1.0f / std::sqrt(len_sq);
        return DirectX::XMFLOAT2(x * inv_len, y * inv_len);
    }

    static bool WaterTechniqueSupportsReflection(uint32_t technique)
    {
        static constexpr std::array<bool, 5> kTechniqueHasReflection{
            false, true, true, true, true
        };

        if (technique >= kTechniqueHasReflection.size()) {
            return false;
        }

        return kTechniqueHasReflection[technique];
    }

    void RenderAnimatedProps(ID3D11RenderTargetView* render_target_view,
                             ID3D11DepthStencilView* depth_stencil_view)
    {
        bool anyActive = false;
        for (const auto& ap : m_animated_props)
        {
            if (ap.active && !ap.meshes.empty()) { anyActive = true; break; }
        }
        if (!anyActive)
            return;

        m_deviceContext->OMSetRenderTargets(1, &render_target_view, depth_stencil_view);
        BindSkinnedVertexShader();
        DrawAnimatedPropMeshes(/*glow*/ false);
        BindRegularVertexShader();
    }

public:
    // THE ADDITIVE GLOW OF THE ANIMATED PROPS, drawn by the host AFTER its characters.
    //
    // A legacy layer with blend_state 2 is the client's additive glow (texOp 4, SrcAlpha/One):
    // the teleporter ring walls of Isle of Jade (0x285EA), Isle of Solitude (0x2E13A) and
    // Nomad's Isle (0x22143) are such a layer alone. Drawn like the rest of the prop, the near
    // side of the wall painted over the legs of whoever stood inside. It adds its light with the
    // depth test on and depth write off - and it must come after the characters, which the
    // replay draws after the whole world: drawn before them, a glow that writes no depth is
    // simply painted over, and the player looks in front of the ring instead of inside it.
    //
    // The character passes bind programs and buffers of their own, so this rebinds everything
    // the map's model program reads, and applies the map light gain the way Render() does.
    // THE SEE-THROUGH PROPS (MeshManager::SetMeshGhost), after the characters, the water and the
    // particles, so all of that is already in the frame to show through them. Two passes over the
    // same meshes: the first writes only depth, the second blends at object_color.a and passes
    // only where its depth is the one just written - so each pixel shows the NEAREST surface of
    // the faded props once, whatever order they are drawn in, never their insides stacked up.
    void RenderGhostMeshes(ID3D11RenderTargetView* render_target_view,
                           ID3D11DepthStencilView* depth_stencil_view)
    {
        const auto& ghosts = m_mesh_manager->GetGhostMeshIds();
        if (ghosts.empty())
            return;

        const float gain = m_map_light_gain;
        m_map_light_gain_in_use = gain;
        RefreshPerFrameCB(m_last_time_elapsed);

        m_deviceContext->OMSetRenderTargets(1, &render_target_view, depth_stencil_view);
        m_deviceContext->VSSetConstantBuffers(PER_FRAME_CB_SLOT, 1, m_per_frame_cb.GetAddressOf());
        m_deviceContext->VSSetConstantBuffers(PER_CAMERA_CB_SLOT, 1, m_per_camera_cb.GetAddressOf());
        m_deviceContext->VSSetConstantBuffers(PER_TERRAIN_CB_SLOT, 1, m_per_terrain_cb.GetAddressOf());
        m_deviceContext->PSSetConstantBuffers(PER_FRAME_CB_SLOT, 1, m_per_frame_cb.GetAddressOf());
        m_deviceContext->PSSetConstantBuffers(PER_CAMERA_CB_SLOT, 1, m_per_camera_cb.GetAddressOf());
        m_deviceContext->PSSetConstantBuffers(PER_TERRAIN_CB_SLOT, 1, m_per_terrain_cb.GetAddressOf());
        m_deviceContext->PSSetConstantBuffers(PER_SKY_CB_SLOT, 1, m_per_sky_cb.GetAddressOf());
        m_mesh_manager->BindPerObjectCB();
        BindRegularVertexShader();

        const XMFLOAT3 eye = m_user_camera->GetPosition3f();
        m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Enabled);
        for (const int mesh_id : ghosts)
            m_mesh_manager->RenderMesh(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
                m_stencil_state_manager.get(), eye, m_lod_quality, mesh_id, RenderSelectionState::All, true,
                false, PixelShaderType::OldModel, BlendState::NoColorWrite);

        m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::EnabledNoWrite);
        for (const int mesh_id : ghosts)
            m_mesh_manager->RenderMesh(m_pixel_shaders, m_blend_state_manager.get(), m_rasterizer_state_manager.get(),
                m_stencil_state_manager.get(), eye, m_lod_quality, mesh_id);

        m_deviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_blend_state_manager->SetBlendState(BlendState::AlphaBlend);
        m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Enabled);
        m_map_light_gain_in_use = 1.0f;
        RefreshPerFrameCB(m_last_time_elapsed);
    }

    void RenderAnimatedPropGlow(ID3D11RenderTargetView* render_target_view,
                                ID3D11DepthStencilView* depth_stencil_view)
    {
        bool any = false;
        for (const auto& ap : m_animated_props)
        {
            if (!ap.active || (ap.proceduralGrow && ap.growProgress <= 0.0f))
                continue;
            for (size_t i = 0; i < ap.meshes.size() && !any; i++)
                any = ap.meshes[i] && ap.IsSubmeshVisible(i) && IsAnimatedPropGlow(ap, i);
            if (any)
                break;
        }
        if (!any)
            return;

        const float gain = m_map_light_gain;
        m_map_light_gain_in_use = gain;
        RefreshPerFrameCB(m_last_time_elapsed);

        m_deviceContext->OMSetRenderTargets(1, &render_target_view, depth_stencil_view);
        m_deviceContext->VSSetConstantBuffers(PER_FRAME_CB_SLOT, 1, m_per_frame_cb.GetAddressOf());
        m_deviceContext->VSSetConstantBuffers(PER_CAMERA_CB_SLOT, 1, m_per_camera_cb.GetAddressOf());
        m_deviceContext->VSSetConstantBuffers(PER_TERRAIN_CB_SLOT, 1, m_per_terrain_cb.GetAddressOf());
        m_deviceContext->PSSetConstantBuffers(PER_FRAME_CB_SLOT, 1, m_per_frame_cb.GetAddressOf());
        m_deviceContext->PSSetConstantBuffers(PER_CAMERA_CB_SLOT, 1, m_per_camera_cb.GetAddressOf());
        m_deviceContext->PSSetConstantBuffers(PER_TERRAIN_CB_SLOT, 1, m_per_terrain_cb.GetAddressOf());
        m_deviceContext->PSSetConstantBuffers(PER_SKY_CB_SLOT, 1, m_per_sky_cb.GetAddressOf());
        m_mesh_manager->BindPerObjectCB();
        m_deviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_rasterizer_state_manager->SetRasterizerState(RasterizerStateType::Solid);
        m_blend_state_manager->SetBlendState(BlendState::AdditiveSrcAlpha);
        m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::EnabledNoWrite);
        BindSkinnedVertexShader();

        DrawAnimatedPropMeshes(/*glow*/ true);

        m_blend_state_manager->SetBlendState(BlendState::AlphaBlend);
        m_stencil_state_manager->SetDepthStencilState(DepthStencilStateType::Enabled);
        BindRegularVertexShader();

        m_map_light_gain_in_use = 1.0f;
        RefreshPerFrameCB(m_last_time_elapsed);
    }

private:
    static bool IsAnimatedPropGlow(const MapAnimatedProp& ap, size_t i)
    {
        return i < ap.perObjectCBs.size() && ap.perObjectCBs[i].num_uv_texture_pairs > 0 &&
               ap.perObjectCBs[i].blend_flags[0][0] == 2;
    }

    // Draws the animated props' submeshes: the glow submeshes when `glow`, every other one
    // otherwise. The caller binds the targets, the skinned vertex shader and the blend/depth state.
    void DrawAnimatedPropMeshes(bool glow)
    {
        for (const auto& ap : m_animated_props)
        {
            if (!ap.active)
                continue;

            // A grow prop that has not started growing is not there yet. The asset is a
            // full-length bridge and growProgress only scales it, so at 0 there is nothing
            // to draw: skip the prop instead of submitting a zero-length one.
            if (ap.proceduralGrow && ap.growProgress <= 0.0f)
                continue;

            bool anyHere = false;
            for (size_t i = 0; i < ap.meshes.size() && !anyHere; i++)
                anyHere = ap.meshes[i] && ap.IsSubmeshVisible(i) && IsAnimatedPropGlow(ap, i) == glow;
            if (!anyHere)
                continue;

            auto psIt = m_pixel_shaders.find(ap.pixelShaderType);
            if (psIt != m_pixel_shaders.end() && psIt->second)
            {
                m_deviceContext->PSSetShader(psIt->second->GetShader(), nullptr, 0);
                m_deviceContext->PSSetSamplers(0, 1, psIt->second->GetSamplerState());
                m_deviceContext->PSSetSamplers(1, 1, psIt->second->GetSamplerStateShadow());
            }

            if (ap.doubleSided)
                m_rasterizer_state_manager->SetRasterizerState(RasterizerStateType::Solid_NoCull);

            for (size_t i = 0; i < ap.meshes.size(); i++)
            {
                auto& mesh = ap.meshes[i];
                if (!mesh)
                    continue;

                if (!ap.IsSubmeshVisible(i))
                    continue;

                if (IsAnimatedPropGlow(ap, i) != glow)
                    continue;

                if (i < ap.perObjectCBs.size())
                {
                    PerObjectCB transposedData = ap.perObjectCBs[i];
                    XMMATRIX worldMatrix = XMLoadFloat4x4(&transposedData.world);
                    worldMatrix = XMMatrixTranspose(worldMatrix);
                    XMStoreFloat4x4(&transposedData.world, worldMatrix);
                    // Haze lerps a surface toward the fog colour; on an added glow that would
                    // ADD fog, so the glow keeps it off (bit 12, as a backdrop does).
                    if (glow)
                        transposedData.highlight_state |= 0x1000;
                    m_mesh_manager->SetPerObjectCB(transposedData);
                }

                mesh->Draw(m_deviceContext, m_lod_quality);
            }

            if (ap.doubleSided)
                m_rasterizer_state_manager->SetRasterizerState(RasterizerStateType::Solid);
        }
    }

    void PushPerTerrainCBUpdate()
    {
        if (!m_terrain || !m_per_terrain_cb) {
            return;
        }

        D3D11_MAPPED_SUBRESOURCE mapped_resource{};
        HRESULT hr = m_deviceContext->Map(
            m_per_terrain_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped_resource);
        if (SUCCEEDED(hr)) {
            memcpy(mapped_resource.pData, &m_terrain->m_per_terrain_cb, sizeof(PerTerrainCB));
            m_deviceContext->Unmap(m_per_terrain_cb.Get(), 0);
        }
    }

    ID3D11Device* m_device;
    ID3D11DeviceContext* m_deviceContext;
    InputManager* m_input_manager;
    std::unique_ptr<MeshManager> m_mesh_manager;
    std::unique_ptr<TextureManager> m_texture_manager;
    std::unique_ptr<BlendStateManager> m_blend_state_manager;
    std::unique_ptr<RasterizerStateManager> m_rasterizer_state_manager;
    std::unique_ptr<DepthStencilStateManager> m_stencil_state_manager;
    std::unique_ptr<Camera> m_user_camera;

    // Camera override for model viewer mode
    bool m_cameraOverrideActive = false;
    DirectX::XMFLOAT4X4 m_cameraOverrideView;
    DirectX::XMFLOAT4X4 m_cameraOverrideProj;
    DirectX::XMFLOAT3 m_cameraOverridePos;

    std::unique_ptr<VertexShader> m_vertex_shader;
    std::unique_ptr<SkinnedVertexShader> m_skinned_vertex_shader;
    std::unordered_map<PixelShaderType, std::unique_ptr<PixelShader>> m_pixel_shaders;

    Microsoft::WRL::ComPtr<ID3D11Buffer> m_per_frame_cb;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_per_camera_cb;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_per_terrain_cb;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_per_sky_cb;

    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_water_fresnel_lut_srv;

    Terrain* m_terrain = nullptr;
    PixelShaderType m_terrain_current_pixel_shader_type = PixelShaderType::TerrainRev;

    std::map<uint32_t, std::vector<int>> m_prop_mesh_ids;
    std::vector<int> extra_mesh_ids; // For stuff like spheres and boxes.
    std::vector<MapAnimatedProp> m_animated_props;

    bool m_is_terrain_mesh_set = false;
    int m_terrain_mesh_id = -1;
    int m_terrain_checkered_texture_id = -1;
    int m_terrain_texture_indices_id = -1;
    int m_terrain_shadow_map_id = -1;
    int m_terrain_texture_atlas_id = -1;

    int m_sky_mesh_id = -1;
    int m_clouds_mesh_id = -1;
    int m_water_mesh_id = -1;
    // Set by a host that draws the water itself after its characters (SetWaterDrawnByHost).
    bool m_water_drawn_by_host = false;
    std::vector<int> m_shore_mesh_ids;
    std::vector<int> m_pathfinding_mesh_ids;
    std::vector<std::vector<int>> m_pathfinding_plane_mesh_ids;  // Grouped by plane
    std::vector<int> m_background_mesh_ids;  // props drawn as the backdrop, see SetBackgroundMeshIds
    std::function<void(ID3D11DeviceContext*)> m_world_overlay;  // see SetWorldOverlay

    DirectionalLight m_directionalLight;
    bool m_per_frame_cb_changed = true;
    PerSkyCB m_per_sky_cb_data{
        { 1.0f, 0.001f, 0.0f, 1.0f },
        { 1.0f, -0.0005f, 0.0f, 1.0f },
        { 0.03f, 1.0f, 0.0f, 0.0f },
        { 1.0f, 1.0f, 0.0f, 0.0f },
    };

    LODQuality m_lod_quality = LODQuality::High;

    bool m_should_render_sky = true;
    float m_sky_height = 0;

    bool m_should_render_shadows = true;
    bool m_should_render_water_reflection = true;
    bool m_should_render_fog = true;
    // True is what this renderer has always done; a map with the gate off turns it back off.
    bool m_prop_modulate_2x = true;
    // The user's setting, and the value actually in the per-frame buffer right now. They differ
    // only for the duration of the world pass.
    float m_map_light_gain = 1.0f;
    float m_map_light_gain_in_use = 1.0f;
    bool m_natural_map_light = false;   // flag bit 6, see PerFrameCB.h
    float m_last_time_elapsed = 0.0f;
    bool m_should_render_shadows_for_models = true;

    bool m_should_render_shore_waves = true;
    std::map<int, bool> should_render_shore_mesh_id;

    bool m_should_render_pathfinding = false;
    std::map<int, bool> should_render_pathfinding_mesh_id;
    float m_pathfinding_height_offset = 50.0f;

    bool m_should_rerender_shadows = false;

    bool m_should_use_picking_shader_for_models = false;
    bool m_wireframe_mode = false;

    XMFLOAT4 m_clear_color = { 0.662745118f, 0.662745118f, 0.662745118f, 1 };
    float m_fog_start = 100000000.0f;
    float m_fog_end = 100000000000.0f; 
    float m_fog_start_y = 0;
    float m_fog_end_y = 0;

    float m_water_level = 0.0f;
    bool m_has_manual_water_level_override = false;
    bool m_has_water_settings = false;
    float m_water_surface_base_height = 0.0f;
    float m_water_wave_amplitude = 0.0f;
    uint32_t m_water_technique = 0;
    DirectX::XMFLOAT2 m_water_flow_dir = { 0.70710677f, 0.70710677f };
    bool m_water_reflection_runtime_allowed = false;

    PerCameraCB m_per_camera_cb_data;
    bool m_cameraOverrideHeld = false;   // SetCameraOverrideHeld
};

