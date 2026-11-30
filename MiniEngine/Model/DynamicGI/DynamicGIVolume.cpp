#include "Core/pch.h"
#include "Model/DynamicGI/DynamicGIVolume.h"
#include "Core/Editor/MeasurementConditions.h"
#include "Core/UI/ImGuiLayer.h"
#include "Model/DynamicGI/DynamicGIVolumeBox.h"
#include "Core/Scene/SettingValues.h"

#include <imgui.h>
#include <algorithm>

using namespace Math;

namespace
{
    constexpr float kMinSize = 0.01f;
    constexpr float kMinProbeSpacing = 0.01f;
    constexpr float kDefaultProbeCounts[3] = { 16.0f, 8.0f, 8.0f };
    constexpr uint32_t kMaxUniformRaysPerProbe = 1024;
    constexpr uint32_t kMaxGuidedRaysPerProbe = 1024;
    constexpr uint32_t kMaxEmissiveSamplesPerProbe = 256;
    constexpr float kMaxHysteresis = 0.999f;
    constexpr float kMaxDistanceSharpness = 100.0f;
    constexpr float kMaxSelfShadowBias = 0.5f;
    constexpr float kMaxChebyshevExponent = 8.0f;
    constexpr uint32_t kMaxRelocationIterations = 16;
    constexpr float kMaxProbeOffset = 0.5f;
    constexpr float kMinPushScale = 1.0f;
    constexpr float kMaxPushScale = 2.0f;

    const char* kVisibilityNames[] = { "None", "Shadow Ray", "Chebyshev" };
    const char* kFacingNormalNames[] = { "Geometry", "Shading" };

    const ImU32 kVolumeColor = IM_COL32(64, 200, 255, 255);
    const ImVec4 kOverProbeLimitColor(1.0f, 0.35f, 0.2f, 1.0f);
    const ImU32 kSelectedVolumeColor = IM_COL32(255, 128, 16, 255);

    AxisAlignedBox MakeBounds(Vector3 center, Vector3 size)
    {
        const Vector3 halfSize = Max(size, Vector3(kMinSize)) * 0.5f;
        return AxisAlignedBox(center - halfSize, center + halfSize);
    }

    ProbeLighting::Settings ClampSettings(ProbeLighting::Settings settings)
    {
        settings.probeSpacing = Max(settings.probeSpacing, Vector3(kMinProbeSpacing));
        settings.uniformRaysPerProbe = std::max(1u, std::min(settings.uniformRaysPerProbe, kMaxUniformRaysPerProbe));
        settings.guidedRaysPerProbe = std::min(settings.guidedRaysPerProbe, kMaxGuidedRaysPerProbe);
        settings.emissiveSamplesPerProbe = std::min(settings.emissiveSamplesPerProbe, kMaxEmissiveSamplesPerProbe);
        settings.hysteresis = std::max(0.0f, std::min(settings.hysteresis, kMaxHysteresis));
        settings.spikeLimit = SpikeLimit::ClampSettings(settings.spikeLimit);
        settings.distanceSharpness = std::max(1.0f, std::min(settings.distanceSharpness, kMaxDistanceSharpness));
        settings.backFaceDistanceScale = std::max(0.0f, std::min(settings.backFaceDistanceScale, 1.0f));
        ProbeWeighting::Settings& weighting = settings.weighting;
        weighting.selfShadowBias = std::max(0.0f, std::min(weighting.selfShadowBias, kMaxSelfShadowBias));
        weighting.chebyshevExponent = std::max(1.0f, std::min(weighting.chebyshevExponent, kMaxChebyshevExponent));
        weighting.weightCrushThreshold = std::max(0.0f, std::min(weighting.weightCrushThreshold, 1.0f));
        weighting.minFacingWeight = std::max(0.0f, std::min(weighting.minFacingWeight, 1.0f));
        weighting.maxBackFaceRatio = std::max(0.0f, std::min(weighting.maxBackFaceRatio, 1.0f));
        ProbeRelocation::Settings& relocation = settings.relocation;
        relocation.iterations = std::max(1u, std::min(relocation.iterations, kMaxRelocationIterations));
        relocation.maxOffset = std::max(0.0f, std::min(relocation.maxOffset, kMaxProbeOffset));
        relocation.maxPushScale = std::max(kMinPushScale, std::min(relocation.maxPushScale, kMaxPushScale));
        relocation.minPushScale = std::max(kMinPushScale, std::min(relocation.minPushScale, relocation.maxPushScale));
        relocation.minFrontFaceDistance = std::max(0.0f, std::min(relocation.minFrontFaceDistance, kMaxProbeOffset));
        return settings;
    }

    bool ReadVector(const IniFile::Values& values, const char* key, Vector3& vector)
    {
        const auto text = values.find(key);
        return text != values.end() && SettingValues::ReadVector(text->second, vector);
    }

    void ShowBounds(DynamicGIVolumeComponent& volume)
    {
        ProbeLighting::Volume edited = volume.GetVolume();
        const Vector3 center = edited.bounds.GetCenter();
        const Vector3 size = edited.bounds.GetDimensions();
        float centerValues[3] = { center.GetX(), center.GetY(), center.GetZ() };
        float sizeValues[3] = { size.GetX(), size.GetY(), size.GetZ() };
        const bool movedCenter = ImGui::DragFloat3("Position", centerValues, 1.0f);
        ImGui::SetItemTooltip("Center of the volume in world units. The translate gizmo (W) moves it too.");
        const bool resized = ImGui::DragFloat3("Size", sizeValues, 1.0f, kMinSize, FLT_MAX);
        ImGui::SetItemTooltip("Extent of the volume along the world axes. The scale gizmo (R) resizes it too. "
            "The probe spacing stays, so the probe counts follow the size.");
        if (movedCenter || resized)
        {
            edited.bounds = MakeBounds(Vector3(centerValues[0], centerValues[1], centerValues[2]), Vector3(sizeValues[0], sizeValues[1], sizeValues[2]));
            volume.SetVolume(edited);
        }
        if (ImGui::Button("Fit to Model"))
            volume.FitToModel();
        ImGui::SetItemTooltip("Sets the volume to the bounds of the model.");
    }

    uint32_t CountProbesOfAllVolumes(const DynamicGIVolumeComponent& shown, const ProbeLighting::Volume& edited)
    {
        std::vector<ProbeLighting::Volume> volumes;
        for (const DynamicGIVolumeComponent* volume : FindDynamicGIVolumes())
            volumes.push_back(volume == &shown ? edited : volume->GetVolume());
        return ProbeLighting::CountProbes(volumes);
    }

    void ShowProbeGrid(const DynamicGIVolumeComponent& shown, ProbeLighting::Volume& volume)
    {
        Vector3& spacing = volume.settings.probeSpacing;
        float spacingValues[3] = { spacing.GetX(), spacing.GetY(), spacing.GetZ() };
        if (ImGui::DragFloat3("Probe Spacing", spacingValues, 1.0f, kMinProbeSpacing, FLT_MAX))
            spacing = Vector3(spacingValues[0], spacingValues[1], spacingValues[2]);
        ImGui::SetItemTooltip("Distance between neighboring probes along each world axis. "
            "Each axis gets as many probes as fit in the size of the volume, rounded up, and the grid is centered in the volume.");
        const IrradianceProbeGrid grid = ProbeLighting::DescribeGrid(volume);
        ImGui::Text("Probes: %u x %u x %u = %u", grid.counts[0], grid.counts[1], grid.counts[2], GetProbeCount(grid));
        const uint32_t probesOfAllVolumes = CountProbesOfAllVolumes(shown, volume);
        ImGui::Text("Probes of All Volumes: %u", probesOfAllVolumes);
        ImGui::SetItemTooltip("All Dynamic GI Volumes share one probe atlas, which holds at most %u probes.", ProbeLighting::kMaxProbeCount);
        if (probesOfAllVolumes > ProbeLighting::kMaxProbeCount)
            ImGui::TextColored(kOverProbeLimitColor, "Over %u probes, so the probes do not update and the Probe source gives no indirect light.",
                ProbeLighting::kMaxProbeCount);
    }

    void ShowProbeSettings(ProbeLighting::Settings& probe)
    {
        const uint32_t step = 1;
        ImGui::InputScalar("Rays per Probe", ImGuiDataType_U32, &probe.uniformRaysPerProbe, &step);
        ImGui::SetItemTooltip("Rays that each probe traces on each update, spread evenly over all directions.");
        ImGui::InputScalar("Guided Rays per Probe", ImGuiDataType_U32, &probe.guidedRaysPerProbe, &step);
        ImGui::SetItemTooltip("Rays that each probe traces on each update besides Rays per Probe, toward the directions its earlier rays found bright. "
            "Each ray counts less where the rays are denser, so the irradiance keeps its mean and flickers less. 0 traces none.");
        ImGui::InputScalar("Emissive Samples per Probe", ImGuiDataType_U32, &probe.emissiveSamplesPerProbe, &step);
        ImGui::SetItemTooltip("Points on emissive triangles that each probe traces toward on each update. "
            "Above 0, the probe rays leave out the emission they hit, so emissive light reaches the probes only through these samples. "
            "0 leaves emissive light to the probe rays.");
        ImGui::SliderFloat("Hysteresis", &probe.hysteresis, 0.0f, kMaxHysteresis);
        ImGui::SetItemTooltip("How much of the old irradiance each update keeps.");
        ImGui::Checkbox("Limit Spikes", &probe.spikeLimit.enabled);
        ImGui::SetItemTooltip("Scales down the irradiance of an update that is much brighter than a texel's updates usually are before it is blended in, "
            "so a single bright ray cannot make the probe flash. Each texel keeps the mean and the deviation of the luminance of its updates, "
            "and an update may be as bright as the mean plus Spike Limit Sigmas deviations. Light that stays brighter raises the deviation and gets through "
            "over the updates. The light scaled away is lost. Updates right after the probes are cleared are not limited, and none is while Hysteresis is 0.");
        ImGui::SliderFloat("Spike Limit Sigmas", &probe.spikeLimit.sigmas, SpikeLimit::kMinSigmas, SpikeLimit::kMaxSigmas);
        ImGui::SetItemTooltip("How many deviations above the mean luminance of a texel's updates an update may be. Lower values cut more flashes and lose more light.");
        ImGui::DragFloat("Spike Limit Floor", &probe.spikeLimit.floor, 0.001f, 0.0f, FLT_MAX, "%.4f");
        ImGui::SetItemTooltip("The luminance Limit Spikes never limits an update below, so a texel that keeps no irradiance can still brighten.");
        ImGui::Checkbox("Random Ray Rotation", &probe.randomRayRotation);
        ImGui::SetItemTooltip("Rotates the ray directions of every probe by a new random rotation on each update. "
            "Off traces the same directions on every update.");
        ImGui::SliderFloat("Distance Sharpness", &probe.distanceSharpness, 1.0f, kMaxDistanceSharpness);
        ImGui::SetItemTooltip("Exponent on the cosine between a distance texel and a ray that weights the ray's distance in the texel. "
            "Higher values keep only the rays close to the texel direction. The irradiance keeps the cosine itself.");
        ImGui::SliderFloat("Back Face Distance Scale", &probe.backFaceDistanceScale, 0.0f, 1.0f);
        ImGui::SetItemTooltip("A probe ray that first hits the back face of a single-sided material records no radiance "
            "and this fraction of the distance it hit, so the points beyond that face see the probe as occluded.");
    }

    void ShowWeightingSettings(ProbeWeighting::Settings& weighting)
    {
        int visibility = (int)weighting.visibility;
        if (ImGui::Combo("Visibility", &visibility, kVisibilityNames, IM_ARRAYSIZE(kVisibilityNames)))
            weighting.visibility = (ProbeWeighting::Visibility)visibility;
        ImGui::SetItemTooltip("Which of the probes around a point the interpolation keeps. None keeps all of them. "
            "Shadow Ray traces a ray from the point to each probe and keeps the probes it reaches. "
            "Chebyshev weights each probe by how likely the distances it stored toward the point leave the point visible.");
        ImGui::SliderFloat("Self Shadow Bias", &weighting.selfShadowBias, 0.0f, kMaxSelfShadowBias);
        ImGui::SetItemTooltip("While Visibility is Chebyshev, compares the distances the probes stored with a point this far off the surface "
            "along its geometry normal, as a fraction of the shortest probe spacing, instead of the surface point. "
            "A probe the surface faces then sees the point in front of the distances it stored, and a probe behind the surface beyond them.");
        ImGui::SliderFloat("Chebyshev Exponent", &weighting.chebyshevExponent, 1.0f, kMaxChebyshevExponent);
        ImGui::SetItemTooltip("While Visibility is Chebyshev, raises the visibility weight of each probe to this power. "
            "A point within the distances a probe stored keeps the weight 1, and a point beyond them loses weight faster than with 1.");
        ImGui::SliderFloat("Weight Crush Threshold", &weighting.weightCrushThreshold, 0.0f, 1.0f);
        ImGui::SetItemTooltip("Shrinks the weight of a probe below this threshold, before the trilinear weight, by its square over the threshold's square. "
            "The weight is the product of the classification, visibility, and facing weights. "
            "A probe these weights mark as hidden then gives far less than the probes they keep, even after the weights are normalized. 0 turns it off.");
        ImGui::Checkbox("Facing Weight", &weighting.facing);
        ImGui::SetItemTooltip("Weights each probe by how far it lies in front of the surface, along the normal Facing Normal picks, "
            "so the probes behind a thin wall or cloth give less than the ones the surface faces.");
        ImGui::SliderFloat("Min Facing Weight", &weighting.minFacingWeight, 0.0f, 1.0f);
        ImGui::SetItemTooltip("The facing weight of a probe right behind the surface. A probe the surface faces head-on gets 1 more than this.");
        int facingNormal = (int)weighting.facingNormal;
        if (ImGui::Combo("Facing Normal", &facingNormal, kFacingNormalNames, IM_ARRAYSIZE(kFacingNormalNames)))
            weighting.facingNormal = (ProbeWeighting::FacingNormal)facingNormal;
        ImGui::SetItemTooltip("The normal the facing weight measures the side of a probe against. "
            "Geometry is the triangle's normal, constant across each face. Shading is the interpolated vertex normal with the normal map applied.");
        ImGui::Checkbox("Probe Classification", &weighting.classification);
        ImGui::SetItemTooltip("Leaves out of the interpolation the probes whose rays hit the back faces of single-sided materials more often "
            "than Max Back Face Ratio, such as the probes under a floor or inside a wall. "
            "A point with no probe left around it gets no indirect light.");
        ImGui::SliderFloat("Max Back Face Ratio", &weighting.maxBackFaceRatio, 0.0f, 1.0f);
        ImGui::SetItemTooltip("The largest fraction of a probe's rays, averaged over the updates, that may hit back faces "
            "for the probe to stay in the interpolation. Probe Relocation counts a probe with more as inside geometry too.");
    }

    void ShowRelocationSettings(ProbeRelocation::Settings& relocation)
    {
        ImGui::Checkbox("Probe Relocation", &relocation.enabled);
        ImGui::SetItemTooltip("When the probes are cleared, moves each probe whose rays hit back faces more often than Max Back Face Ratio "
            "through the closest back face it hit, out of the geometry it is in, and each other probe closer than Min Front Face Distance "
            "to a front face away from that face. Changing a setting here or Max Back Face Ratio clears the probes.");
        const uint32_t step = 1;
        ImGui::InputScalar("Relocation Iterations", ImGuiDataType_U32, &relocation.iterations, &step);
        ImGui::SetItemTooltip("How many times each probe traces its rays again from where it is and moves if it is still inside geometry.");
        ImGui::SliderFloat("Max Probe Offset", &relocation.maxOffset, 0.0f, kMaxProbeOffset);
        ImGui::SetItemTooltip("Farthest a probe may move from its grid position along each axis, as a fraction of the shortest probe spacing. "
            "A probe that cannot get out of the geometry within it stays.");
        ImGui::SliderFloat("Back Face Push Max Scale", &relocation.maxPushScale, kMinPushScale, kMaxPushScale);
        ImGui::SetItemTooltip("The move tries the vector to the closest back face times scales from this down to Back Face Push Min Scale "
            "and takes the first that stays within Max Probe Offset. 1 puts the probe on the face, 2 as far beyond it as it was inside.");
        ImGui::SliderFloat("Back Face Push Min Scale", &relocation.minPushScale, kMinPushScale, kMaxPushScale);
        ImGui::SetItemTooltip("The smallest scale the move tries. Above 1 keeps the probe off the face it passed, "
            "and leaves more probes where they are when Max Probe Offset is tight.");
        ImGui::SliderFloat("Min Front Face Distance", &relocation.minFrontFaceDistance, 0.0f, kMaxProbeOffset);
        ImGui::SetItemTooltip("Closest a probe outside geometry may stay to the front face its rays hit closest, "
            "as a fraction of the shortest probe spacing. A closer probe moves straight away from that face until it is this far, "
            "or halfway to what lies behind it if that is nearer. A probe the move would take beyond Max Probe Offset stays. 0 moves none.");
    }
}

DynamicGIVolumeComponent::DynamicGIVolumeComponent(std::function<AxisAlignedBox()> findModelBounds)
    : Component({ "Position", "Size", "Probe Spacing", "Rays per Probe", "Guided Rays per Probe", "Emissive Samples per Probe", "Hysteresis", "Limit Spikes", "Spike Limit Sigmas", "Spike Limit Floor", "Random Ray Rotation", "Distance Sharpness",
        "Back Face Distance Scale", "Visibility", "Self Shadow Bias", "Chebyshev Exponent",
        "Weight Crush Threshold", "Facing Weight", "Min Facing Weight", "Facing Normal", "Probe Classification", "Max Back Face Ratio",
        "Probe Relocation", "Relocation Iterations", "Max Probe Offset", "Back Face Push Max Scale", "Back Face Push Min Scale", "Min Front Face Distance" }),
    m_FindModelBounds(std::move(findModelBounds))
{
}

void DynamicGIVolumeComponent::SetVolume(const ProbeLighting::Volume& volume)
{
    m_Volume.bounds = MakeBounds(volume.bounds.GetCenter(), volume.bounds.GetDimensions());
    m_Volume.settings = ClampSettings(volume.settings);
}

void DynamicGIVolumeComponent::FitToModel()
{
    const AxisAlignedBox model = m_FindModelBounds();
    m_Volume.bounds = MakeBounds(model.GetCenter(), model.GetDimensions());
}

void DynamicGIVolumeComponent::SaveSettings(IniFile::Values& values) const
{
    values["Position"] = SettingValues::FormatVector(m_Volume.bounds.GetCenter());
    values["Size"] = SettingValues::FormatVector(m_Volume.bounds.GetDimensions());

    const ProbeLighting::Settings& probe = m_Volume.settings;
    values["Probe Spacing"] = SettingValues::FormatVector(probe.probeSpacing);
    values["Rays per Probe"] = std::to_string(probe.uniformRaysPerProbe);
    values["Guided Rays per Probe"] = std::to_string(probe.guidedRaysPerProbe);
    values["Emissive Samples per Probe"] = std::to_string(probe.emissiveSamplesPerProbe);
    values["Hysteresis"] = MeasurementConditions::FormatFloat(probe.hysteresis);
    values["Limit Spikes"] = SettingValues::FormatFlag(probe.spikeLimit.enabled);
    values["Spike Limit Sigmas"] = MeasurementConditions::FormatFloat(probe.spikeLimit.sigmas);
    values["Spike Limit Floor"] = MeasurementConditions::FormatFloat(probe.spikeLimit.floor);
    values["Random Ray Rotation"] = SettingValues::FormatFlag(probe.randomRayRotation);
    values["Distance Sharpness"] = MeasurementConditions::FormatFloat(probe.distanceSharpness);
    values["Back Face Distance Scale"] = MeasurementConditions::FormatFloat(probe.backFaceDistanceScale);
    values["Visibility"] = kVisibilityNames[(int)probe.weighting.visibility];
    values["Self Shadow Bias"] = MeasurementConditions::FormatFloat(probe.weighting.selfShadowBias);
    values["Chebyshev Exponent"] = MeasurementConditions::FormatFloat(probe.weighting.chebyshevExponent);
    values["Weight Crush Threshold"] = MeasurementConditions::FormatFloat(probe.weighting.weightCrushThreshold);
    values["Facing Weight"] = SettingValues::FormatFlag(probe.weighting.facing);
    values["Min Facing Weight"] = MeasurementConditions::FormatFloat(probe.weighting.minFacingWeight);
    values["Facing Normal"] = kFacingNormalNames[(int)probe.weighting.facingNormal];
    values["Probe Classification"] = SettingValues::FormatFlag(probe.weighting.classification);
    values["Max Back Face Ratio"] = MeasurementConditions::FormatFloat(probe.weighting.maxBackFaceRatio);
    values["Probe Relocation"] = SettingValues::FormatFlag(probe.relocation.enabled);
    values["Relocation Iterations"] = std::to_string(probe.relocation.iterations);
    values["Max Probe Offset"] = MeasurementConditions::FormatFloat(probe.relocation.maxOffset);
    values["Back Face Push Max Scale"] = MeasurementConditions::FormatFloat(probe.relocation.maxPushScale);
    values["Back Face Push Min Scale"] = MeasurementConditions::FormatFloat(probe.relocation.minPushScale);
    values["Min Front Face Distance"] = MeasurementConditions::FormatFloat(probe.relocation.minFrontFaceDistance);

}

void DynamicGIVolumeComponent::LoadSettings(const IniFile::Values& values)
{
    const AxisAlignedBox model = m_FindModelBounds();
    Vector3 center = model.GetCenter();
    Vector3 size = model.GetDimensions();
    ReadVector(values, "Position", center);
    ReadVector(values, "Size", size);
    const AxisAlignedBox bounds = MakeBounds(center, size);

    ProbeLighting::Settings probe;
    probe.probeSpacing = bounds.GetDimensions() / Vector3(kDefaultProbeCounts[0], kDefaultProbeCounts[1], kDefaultProbeCounts[2]);
    ReadVector(values, "Probe Spacing", probe.probeSpacing);
    SettingValues::ReadUInt(values, "Rays per Probe", probe.uniformRaysPerProbe);
    SettingValues::ReadUInt(values, "Guided Rays per Probe", probe.guidedRaysPerProbe);
    SettingValues::ReadUInt(values, "Emissive Samples per Probe", probe.emissiveSamplesPerProbe);
    SettingValues::ReadFloat(values, "Hysteresis", probe.hysteresis);
    SettingValues::ReadFlag(values, "Limit Spikes", probe.spikeLimit.enabled);
    SettingValues::ReadFloat(values, "Spike Limit Sigmas", probe.spikeLimit.sigmas);
    SettingValues::ReadFloat(values, "Spike Limit Floor", probe.spikeLimit.floor);
    SettingValues::ReadFlag(values, "Random Ray Rotation", probe.randomRayRotation);
    SettingValues::ReadFloat(values, "Distance Sharpness", probe.distanceSharpness);
    SettingValues::ReadFloat(values, "Back Face Distance Scale", probe.backFaceDistanceScale);
    SettingValues::ReadName(values, "Visibility", kVisibilityNames, probe.weighting.visibility);
    SettingValues::ReadFloat(values, "Self Shadow Bias", probe.weighting.selfShadowBias);
    SettingValues::ReadFloat(values, "Chebyshev Exponent", probe.weighting.chebyshevExponent);
    SettingValues::ReadFloat(values, "Weight Crush Threshold", probe.weighting.weightCrushThreshold);
    SettingValues::ReadFlag(values, "Facing Weight", probe.weighting.facing);
    SettingValues::ReadFloat(values, "Min Facing Weight", probe.weighting.minFacingWeight);
    SettingValues::ReadName(values, "Facing Normal", kFacingNormalNames, probe.weighting.facingNormal);
    SettingValues::ReadFlag(values, "Probe Classification", probe.weighting.classification);
    SettingValues::ReadFloat(values, "Max Back Face Ratio", probe.weighting.maxBackFaceRatio);
    SettingValues::ReadFlag(values, "Probe Relocation", probe.relocation.enabled);
    SettingValues::ReadUInt(values, "Relocation Iterations", probe.relocation.iterations);
    SettingValues::ReadFloat(values, "Max Probe Offset", probe.relocation.maxOffset);
    SettingValues::ReadFloat(values, "Back Face Push Max Scale", probe.relocation.maxPushScale);
    SettingValues::ReadFloat(values, "Back Face Push Min Scale", probe.relocation.minPushScale);
    SettingValues::ReadFloat(values, "Min Front Face Distance", probe.relocation.minFrontFaceDistance);

    SetVolume({ bounds, probe });

}

Vector3 DynamicGIVolumeIcon::GetPosition() const
{
    return m_Volume.GetVolume().bounds.GetCenter();
}

void DynamicGIVolumeIcon::SetPosition(Vector3 position)
{
    ProbeLighting::Volume volume = m_Volume.GetVolume();
    volume.bounds = MakeBounds(position, volume.bounds.GetDimensions());
    m_Volume.SetVolume(volume);
}

void DynamicGIVolumeIcon::Draw(const Camera& camera, bool selected) const
{
    ImVec2 icon;
    if (!SceneEditor::ProjectToScene(camera, GetPosition(), icon))
        return;
    const float radius = SceneEditor::GetIconRadius();
    const float thickness = radius * 0.15f;
    const float half = radius * 0.6f;
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRect(ImVec2(icon.x - half, icon.y - half), ImVec2(icon.x + half, icon.y + half), kVolumeColor, 0.0f, 0, thickness);
    drawList->AddCircleFilled(icon, radius * 0.2f, kVolumeColor);
    if (selected)
        drawList->AddCircle(icon, radius * 1.2f, kSelectedVolumeColor, 0, thickness);
}

void DynamicGIVolumeIcon::Scale(const Camera& camera)
{
    ProbeLighting::Volume volume = m_Volume.GetVolume();
    Matrix4 transform(Matrix3::MakeScale(volume.bounds.GetDimensions()), volume.bounds.GetCenter());
    if (!SceneEditor::Manipulate(camera, ImGuizmo::SCALE, ImGuizmo::LOCAL, transform))
        return;
    const Matrix3 scaled = transform.Get3x3();
    volume.bounds = MakeBounds(volume.bounds.GetCenter(), Vector3(Length(scaled.GetX()), Length(scaled.GetY()), Length(scaled.GetZ())));
    m_Volume.SetVolume(volume);
}

void AssembleDynamicGIVolume(Scene::Object& object, std::function<AxisAlignedBox()> findModelBounds)
{
    DynamicGIVolumeComponent& volume = object.AddComponent<DynamicGIVolumeComponent>(std::move(findModelBounds));
    object.AddComponent<DynamicGIVolumeIcon>(volume);
}

void ShowDynamicGIVolumeDetails(DynamicGIVolumeComponent& volume)
{
    ImGui::SeparatorText("Bounds");
    ShowBounds(volume);

    ProbeLighting::Volume edited = volume.GetVolume();
    ImGui::SeparatorText("Probes");
    ShowProbeGrid(volume, edited);
    ShowProbeSettings(edited.settings);
    ImGui::SeparatorText("Weighting");
    ShowWeightingSettings(edited.settings.weighting);
    ImGui::SeparatorText("Probe Relocation");
    ShowRelocationSettings(edited.settings.relocation);
    volume.SetVolume(edited);
}

void DrawSelectedDynamicGIVolume(GraphicsContext& context, const Camera& camera)
{
    const Scene::Object* selected = SceneEditor::GetSelectedObject();
    const DynamicGIVolumeComponent* volume = selected != nullptr ? selected->FindComponent<DynamicGIVolumeComponent>() : nullptr;
    if (volume != nullptr && ImGuiLayer::IsVisible())
        DynamicGIVolumeBox::Draw(context, camera, volume->GetVolume().bounds);
}

std::string GetDynamicGIVolumeName(uint32_t number)
{
    const std::string name = "Dynamic GI Volume";
    return number == 1 ? name : name + " " + std::to_string(number);
}

std::vector<const DynamicGIVolumeComponent*> FindDynamicGIVolumes(void)
{
    std::vector<const DynamicGIVolumeComponent*> volumes;
    for (const Scene::Object* object : Scene::GetOptionalObjects())
    {
        const DynamicGIVolumeComponent* volume = object->FindComponent<DynamicGIVolumeComponent>();
        if (volume != nullptr && Scene::HasObject(*object))
            volumes.push_back(volume);
    }
    return volumes;
}

std::vector<ProbeLighting::Volume> ListDynamicGIVolumes(void)
{
    std::vector<ProbeLighting::Volume> volumes;
    for (const DynamicGIVolumeComponent* volume : FindDynamicGIVolumes())
        volumes.push_back(volume->GetVolume());
    return volumes;
}
