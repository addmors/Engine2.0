#include "engine/assets/Animator.hpp"

#include <algorithm>
#include <cmath>
#include <execution>
#include <functional>
#include <limits>
#include <numeric>
#include <unordered_map>
#include <utility>

#include "engine/core/Log.hpp"

namespace engine {

// Nested type shared with the header's pose pipeline.
using Trs = Animator::Trs;

// Position/scale-like key interpolation (works for PositionKey and ScalingKey).
// Keys are sorted by time, so the segment is found by binary search —
// O(log keys) per channel per frame instead of a linear scan.
template <typename Key>
glm::vec3 interpolateVec3Key(const std::vector<Key>& keys, float tick)
{
    if (keys.empty()) {
        return {0.0F, 0.0F, 0.0F};
    }
    if (tick <= keys.front().time || keys.size() == 1) {
        return keys.front().value;
    }
    if (tick >= keys.back().time) {
        return keys.back().value;
    }
    // tick is strictly inside (front, back): the first key with time > tick
    // and its predecessor bracket the sample point.
    const auto next = std::upper_bound(keys.begin(), keys.end(), tick,
        [](float t, const Key& key) { return t < key.time; });
    const Key& prev = *(next - 1);
    const float span = next->time - prev.time;
    const float t = span > 0.0F ? (tick - prev.time) / span : 0.0F;
    return prev.value + (next->value - prev.value) * t;
}

// Rotation key interpolation (spherical), binary-searched like interpolateVec3Key.
glm::quat interpolateQuat(const std::vector<RotationKey>& keys, float tick)
{
    if (keys.empty()) {
        return glm::quat{1.0F, 0.0F, 0.0F, 0.0F};
    }
    if (tick <= keys.front().time || keys.size() == 1) {
        return keys.front().value;
    }
    if (tick >= keys.back().time) {
        return keys.back().value;
    }
    const auto next = std::upper_bound(keys.begin(), keys.end(), tick,
        [](float t, const RotationKey& key) { return t < key.time; });
    const RotationKey& prev = *(next - 1);
    const float span = next->time - prev.time;
    const float t = span > 0.0F ? (tick - prev.time) / span : 0.0F;
    return glm::slerp(prev.value, next->value, t);
}

// Decomposes a pure TRS matrix (assimp node transforms are TRS). Member so
// the ragdoll's body -> node back-conversion shares this exact code path.
Animator::Trs Animator::decomposeTrs(const glm::mat4& m)
{
    Trs out;
    out.translation = glm::vec3{m[3]};

    const glm::vec3 x{m[0]};
    const glm::vec3 y{m[1]};
    const glm::vec3 z{m[2]};
    out.scaling = {glm::length(x), glm::length(y), glm::length(z)};

    glm::mat3 rotation;
    rotation[0] = x / (out.scaling.x != 0.0F ? out.scaling.x : 1.0F);
    rotation[1] = y / (out.scaling.y != 0.0F ? out.scaling.y : 1.0F);
    rotation[2] = z / (out.scaling.z != 0.0F ? out.scaling.z : 1.0F);
    out.rotation = glm::quat_cast(rotation);
    return out;
}

glm::mat4 composeTrs(const Trs& trs)
{
    glm::mat4 result = glm::translate(glm::mat4{1.0F}, trs.translation);
    result *= glm::mat4_cast(trs.rotation);
    result = glm::scale(result, trs.scaling);
    return result;
}

Animator::Animator(const Model& model)
    : m_model(model)
{
    flattenTree();

    m_inverseBind.resize(static_cast<size_t>(model.boneCount()), glm::mat4{1.0F});
    for (const auto& [name, info] : model.bones()) {
        m_inverseBind[static_cast<size_t>(info.id)] = info.offsetMatrix;
    }
    m_channelMaps.resize(model.animations().size());
    m_palette.resize(static_cast<size_t>(model.boneCount()), glm::mat4{1.0F});

    m_currentPose.nodeTransforms.resize(m_nodes.size());
    m_transitFrom.nodeTransforms.resize(m_nodes.size());
    m_transitTo.nodeTransforms.resize(m_nodes.size());
    // Seed the live pose with the bind pose (not default-identity TRS) so a
    // crossFadeTo() / snapshotPose() before the first update() freezes a
    // meaningful pose.
    for (size_t i = 0; i < m_nodes.size(); ++i) {
        m_currentPose.nodeTransforms[i] = m_nodes[i].staticTransform;
    }
    composePalette(m_currentPose); // globals + palette for the bind pose
}

void Animator::flattenTree()
{
    // DFS pre-order: parents always precede children in m_nodes.
    std::function<void(const ModelNode&, int)> visit = [&](const ModelNode& node, int parentIndex) {
        FlatNode flat;
        flat.name = node.name;
        flat.parentIndex = parentIndex;
        flat.staticTransform = decomposeTrs(node.transformation);
        if (const auto it = m_model.bones().find(node.name); it != m_model.bones().end()) {
            flat.boneId = it->second.id;
        }
        const int index = static_cast<int>(m_nodes.size());
        m_nodes.push_back(std::move(flat));

        for (const auto& child : node.children) {
            visit(child, index);
        }
    };
    visit(m_model.root(), -1);
}

void Animator::buildChannelMap(size_t clipIndex) const
{
    // Built maps are exactly m_nodes.size() wide, so the width test doubles as
    // the "already built" flag (robust even for a zero-channel clip or a
    // node-less rig, where an empty-vector test would re-run every frame).
    if (clipIndex >= m_channelMaps.size() || m_channelMaps[clipIndex].size() == m_nodes.size()) {
        return;
    }
    const Animation& clip = m_model.animations()[clipIndex];

    // Local name -> flat node index, built once per call: O(nodes + channels)
    // instead of a nodeIndexForBone() sweep per channel. The keys are views
    // into the stable FlatNode::name strings; the map dies with this call.
    std::unordered_map<std::string_view, size_t> nodeByName;
    nodeByName.reserve(m_nodes.size());
    for (size_t i = 0; i < m_nodes.size(); ++i) {
        nodeByName.emplace(m_nodes[i].name, i);
    }

    auto& map = m_channelMaps[clipIndex];
    map.assign(m_nodes.size(), -1);
    for (size_t c = 0; c < clip.channels.size(); ++c) {
        const auto it = nodeByName.find(clip.channels[c].boneName);
        // First channel for a node wins (same convention as nodeIndexForBone
        // and the old name-keyed map); channels for unknown nodes are dropped.
        if (it != nodeByName.end() && map[it->second] < 0) {
            map[it->second] = static_cast<int>(c);
        }
    }
}

void Animator::play(size_t clipIndex, float speed)
{
    if (clipIndex >= m_model.animations().size()) {
        return;
    }
    m_transiting = false; // hard switch: no pull-in
    m_currentClip = clipIndex;
    m_speed = speed;
    m_time = 0.0F;
}

void Animator::crossFadeTo(size_t clipIndex, float fadeDuration, float speed)
{
    if (clipIndex >= m_model.animations().size() || clipIndex == m_currentClip) {
        return;
    }
    // Old-engine recipe (MenegerAnimation::resetCur -> TransitAnimation):
    // freeze the live pose as the blend source — a call mid-transit re-freezes
    // from the already-blended pose, exactly like the old getNowPos() capture.
    m_transitFrom = m_currentPose;
    // Destination: the new clip's frame-0 pose, held static for the whole
    // pull-in (the old zeroPos = GetKeyframeTransform(0)).
    buildChannelMap(clipIndex);
    samplePose(m_model.animations()[clipIndex], m_channelMaps[clipIndex], 0.0F, m_transitTo);

    m_transiting = true;
    m_transitTime = 0.0F;
    m_transitDuration = fadeDuration;
    m_currentClip = clipIndex;
    m_speed = speed;
    m_time = 0.0F; // the new clip's clock stays put until the pull-in ends
}

void Animator::update(float deltaSeconds)
{
    if (m_model.animations().empty() || m_nodes.empty()) {
        return;
    }

    // Velocity bookkeeping for external drivers: the globals being replaced
    // here are the previous SAMPLED pose — remember them with the interval
    // the pose actually advanced by (both the transit glide and the clip
    // sampling move the pose over this many real seconds).
    if (m_poseOverridden || !m_globalsSampled) {
        // The constructor's bind pose is not a sample, and a ragdoll pose
        // differenced against a clip pose would fabricate motion — drop it.
        m_poseOverridden = false;
        m_previousGlobals.clear();
    } else {
        m_previousGlobals = m_globals;
    }
    m_previousDelta = deltaSeconds;

    if (m_transiting) {
        // Pull-in phase: glide the frozen pose into the new clip's frame-0
        // pose. The clip itself does not advance here (the old engine only
        // resumed PlayAnimation after the transit), so once the pull-in ends
        // the playback below picks up seamlessly from time 0 == m_transitTo.
        m_transitTime += deltaSeconds;
        const float blend = m_transitDuration > 0.0F
            ? std::clamp(m_transitTime / m_transitDuration, 0.0F, 1.0F)
            : 1.0F;
        blendPoses(m_transitFrom, m_transitTo, blend, m_currentPose);

        if (blend >= 1.0F) {
            m_transiting = false;
            m_time = 0.0F; // the new clip starts playing from its beginning
        }
        composePalette(m_currentPose);
        m_globalsSampled = true;
        return;
    }

    m_time += deltaSeconds * m_speed;
    buildChannelMap(m_currentClip);
    const Animation& current = m_model.animations()[m_currentClip];
    samplePose(current, m_channelMaps[m_currentClip], m_time, m_currentPose);

    composePalette(m_currentPose);
    m_globalsSampled = true;
}

void Animator::samplePose(const Animation& clip, const std::vector<int>& nodeToChannel,
    float timeSeconds, Pose& out) const
{
    const float ticksPerSecond = clip.ticksPerSecond > 0.0F ? clip.ticksPerSecond : 25.0F;
    const float duration = std::max(clip.duration, 0.001F);
    float tick = std::fmod(timeSeconds * ticksPerSecond, duration);
    if (tick < 0.0F) {
        tick += duration;
    }

    for (size_t nodeIndex = 0; nodeIndex < m_nodes.size(); ++nodeIndex) {
        const FlatNode& node = m_nodes[nodeIndex];
        Trs trs = node.staticTransform;

        // Precomputed node -> channel index: no per-frame string hashing.
        if (const int channelIndex = nodeToChannel[nodeIndex]; channelIndex >= 0) {
            const BoneChannel& channel = clip.channels[static_cast<size_t>(channelIndex)];
            trs.translation = interpolateVec3Key(channel.positions, tick);
            trs.rotation = interpolateQuat(channel.rotations, tick);
            trs.scaling = interpolateVec3Key(channel.scalings, tick);
        }
        out.nodeTransforms[nodeIndex] = trs;
    }
}

void Animator::blendPoses(const Pose& from, const Pose& to, float blendFactor, Pose& out) const
{
    for (size_t i = 0; i < m_nodes.size(); ++i) {
        const Trs& a = from.nodeTransforms[i];
        const Trs& b = to.nodeTransforms[i];
        Trs blended;
        blended.translation = a.translation + (b.translation - a.translation) * blendFactor;
        blended.rotation = glm::slerp(a.rotation, b.rotation, blendFactor);
        blended.scaling = a.scaling + (b.scaling - a.scaling) * blendFactor;
        out.nodeTransforms[i] = blended;
    }
}

void Animator::composePalette(const Pose& pose)
{
    composePose(pose, m_globals, m_palette);
}

void Animator::composePose(const Pose& pose, std::vector<glm::mat4>& globals,
    std::vector<glm::mat4>& palette) const
{
    // Single space for the whole rig: the loader keeps the scene in the file's
    // own units (no assimp unit wrap — see Model::loadFromFile), so the node
    // hierarchy, the vertices and the skin offset matrices all live in the
    // same centimeters and the palette is simply global * inverseBind.
    globals.resize(m_nodes.size(), glm::mat4{1.0F});
    palette.resize(static_cast<size_t>(m_model.boneCount()), glm::mat4{1.0F});

    for (size_t i = 0; i < m_nodes.size(); ++i) {
        const FlatNode& node = m_nodes[i];
        const glm::mat4 parent = node.parentIndex >= 0 ? globals[static_cast<size_t>(node.parentIndex)]
                                                       : glm::mat4{1.0F};
        globals[i] = parent * composeTrs(pose.nodeTransforms[i]);

        if (node.boneId >= 0) {
            palette[static_cast<size_t>(node.boneId)]
                = globals[i] * m_inverseBind[static_cast<size_t>(node.boneId)];
        }
    }
}

std::vector<glm::vec3> Animator::skinnedVerticesForBone(std::string_view name) const
{
    const int root = nodeIndexForBone(name);
    if (root < 0) { return {}; }
    std::vector<bool> included(m_palette.size(), false);
    for (size_t i = 0; i < m_nodes.size(); ++i) {
        int ancestor = static_cast<int>(i);
        while (ancestor >= 0 && ancestor != root) {
            ancestor = m_nodes[static_cast<size_t>(ancestor)].parentIndex;
        }
        if (ancestor == root && m_nodes[i].boneId >= 0) {
            included[static_cast<size_t>(m_nodes[i].boneId)] = true;
        }
    }
    std::vector<glm::vec3> result;
    for (const auto& mesh : m_model.meshes()) {
        for (const auto& vertex : mesh.vertices) {
            float weight = 0.0F;
            for (size_t i = 0; i < vertex.boneIds.size(); ++i) {
                const int id = vertex.boneIds[i];
                if (id < 0 || vertex.boneWeights[i] <= 0.0F) { continue; }
                const auto index = static_cast<size_t>(id);
                if (included[index]) { weight += vertex.boneWeights[i]; }
            }
            if (weight < 0.5F) { continue; }
            glm::vec4 position{0.0F};
            for (size_t i = 0; i < vertex.boneIds.size(); ++i) {
                const int id = vertex.boneIds[i];
                if (id < 0 || vertex.boneWeights[i] <= 0.0F) { continue; }
                position += vertex.boneWeights[i]
                    * (m_palette[static_cast<size_t>(id)] * glm::vec4{vertex.position, 1.0F});
            }
            result.emplace_back(position);
        }
    }
    return result;
}

float Animator::clipLowestPoint(size_t clipIndex, int samples) const
{
    const auto& animations = m_model.animations();
    if (clipIndex >= animations.size() || samples < 1) {
        return 0.0F;
    }
    const Animation& clip = animations[clipIndex];

    // Shared lazy cache (mutable member): this const sampler populates the
    // clip's entry on first use instead of rebuilding a local map every call.
    buildChannelMap(clipIndex);
    const std::vector<int>& channels = m_channelMaps[clipIndex];

    const float seconds = clip.duration / (clip.ticksPerSecond > 0.0F ? clip.ticksPerSecond : 25.0F);
    const auto sampleLowest = [&](int sample) {
        // Each worker owns its scratch storage; the channel cache is built
        // before dispatch and the model and live pose are only read here.
        Pose pose;
        pose.nodeTransforms.resize(m_nodes.size());
        std::vector<glm::mat4> globals;
        std::vector<glm::mat4> palette;
        samplePose(clip, channels, seconds * static_cast<float>(sample) / static_cast<float>(samples), pose);
        composePose(pose, globals, palette);

        float lowest = std::numeric_limits<float>::max();
        for (const auto& mesh : m_model.meshes()) {
            for (const auto& vertex : mesh.vertices) {
                if (vertex.boneWeights[0] == 0.0F && vertex.boneWeights[1] == 0.0F
                    && vertex.boneWeights[2] == 0.0F && vertex.boneWeights[3] == 0.0F) {
                    lowest = std::min(lowest, vertex.position.y);
                    continue;
                }
                // Only Y is needed. Preserve the GPU's per-weight order,
                // without computing the other three result components.
                float skinnedY = 0.0F;
                for (int w = 0; w < 4; ++w) {
                    if (vertex.boneIds[w] >= 0 && vertex.boneWeights[w] > 0.0F) {
                        const auto& matrix = palette[static_cast<size_t>(vertex.boneIds[w])];
                        const float y = matrix[0].y * vertex.position.x
                            + matrix[1].y * vertex.position.y
                            + matrix[2].y * vertex.position.z + matrix[3].y;
                        skinnedY += vertex.boneWeights[w] * y;
                    }
                }
                lowest = std::min(lowest, skinnedY);
            }
        }
        return lowest;
    };

    std::vector<int> sampleIndices(static_cast<size_t>(samples));
    std::iota(sampleIndices.begin(), sampleIndices.end(), 0);
    const float lowest = std::transform_reduce(std::execution::par,
        sampleIndices.begin(), sampleIndices.end(), std::numeric_limits<float>::max(),
        [](float a, float b) { return std::min(a, b); }, sampleLowest);
    return lowest == std::numeric_limits<float>::max() ? 0.0F : lowest;
}

std::string_view Animator::clipName(size_t clipIndex) const
{
    return clipIndex < m_model.animations().size() ? m_model.animations()[clipIndex].name : std::string_view{};
}

Animator::GaitProfile Animator::measureGait(size_t clipIndex, float modelScale, int samples) const
{
    GaitProfile result;
    if (clipIndex >= m_model.animations().size() || !std::isfinite(modelScale) || modelScale <= 0.0F) return result;
    const auto& clip = m_model.animations()[clipIndex];
    result.duration = clip.duration / (clip.ticksPerSecond > 0.0F ? clip.ticksPerSecond : 25.0F);
    const int left = nodeIndexForBone("LeftFoot");
    const int right = nodeIndexForBone("RightFoot");
    if (left < 0 || right < 0 || result.duration <= 0.0F) return result;
    samples = std::clamp(samples, 16, 512);
    buildChannelMap(clipIndex);
    std::vector<glm::vec3> feet[2];
    float minimum[2]{std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    Pose pose;
    pose.nodeTransforms.resize(m_nodes.size());
    std::vector<glm::mat4> globals, palette;
    for (int sample = 0; sample <= samples; ++sample) {
        samplePose(clip, m_channelMaps[clipIndex], result.duration * static_cast<float>(sample) / static_cast<float>(samples), pose);
        composePose(pose, globals, palette);
        const int nodes[]{left, right};
        for (int foot = 0; foot < 2; ++foot) {
            const glm::vec3 p = glm::vec3(globals[static_cast<size_t>(nodes[foot])][3]) * modelScale;
            feet[foot].push_back(p);
            minimum[foot] = std::min(minimum[foot], p.y);
        }
    }
    result.leftMinHeight = minimum[0];
    result.rightMinHeight = minimum[1];
    std::vector<float> speeds;
    const float rate = static_cast<float>(samples) / result.duration;
    for (int foot = 0; foot < 2; ++foot) {
        // Exclude the endpoint: imported loops may wrap to frame zero there.
        for (int sample = 1; sample < samples; ++sample) {
            const auto a = feet[foot][static_cast<size_t>(sample - 1)];
            const auto b = feet[foot][static_cast<size_t>(sample)];
            if (std::max(a.y, b.y) > minimum[foot] + 0.035F) continue;
            const glm::vec3 velocity = (b - a) * rate;
            const float speed = glm::length(glm::vec2{velocity.x, velocity.z});
            if (std::isfinite(speed) && speed < 12.0F) speeds.push_back(speed);
        }
    }
    if (!speeds.empty()) {
        const auto middle = speeds.begin() + static_cast<std::ptrdiff_t>(speeds.size() / 2);
        std::nth_element(speeds.begin(), middle, speeds.end());
        result.groundSpeed = *middle >= 0.05F ? *middle : 0.0F;
    }
    return result;
}

float Animator::normalizedTime() const
{
    if (m_currentClip >= m_model.animations().size()) {
        return 0.0F;
    }
    const Animation& clip = m_model.animations()[m_currentClip];
    const float seconds = clip.duration / (clip.ticksPerSecond > 0.0F ? clip.ticksPerSecond : 25.0F);
    return seconds > 0.0F ? std::fmod(m_time, seconds) / seconds : 0.0F;
}

void Animator::overridePose(const std::vector<Trs>& nodeTransforms)
{
    if (nodeTransforms.size() != m_nodes.size()) {
        Log::warn("overridePose: {} transforms for {} flat nodes — ignored",
            nodeTransforms.size(), m_nodes.size());
        return;
    }
    m_transiting = false; // an external pose replaces any pending transit
    // The overridden pose is not a clip sample: the next update() must not
    // difference it against a freshly sampled one (fabricated velocities).
    m_poseOverridden = true;
    commitPose(nodeTransforms);
}

void Animator::commitPose(const std::vector<Trs>& nodeTransforms)
{
    if (nodeTransforms.size() != m_nodes.size()) {
        Log::warn("commitPose: {} transforms for {} flat nodes — ignored",
            nodeTransforms.size(), m_nodes.size());
        return;
    }
    // Transit state intentionally untouched: an IK pass edits the pose the
    // pull-in produced, it does not own it.
    m_currentPose.nodeTransforms = nodeTransforms;
    composePalette(m_currentPose);
}

int Animator::nodeIndexForBone(std::string_view name) const
{
    for (size_t i = 0; i < m_nodes.size(); ++i) {
        if (m_nodes[i].name == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int Animator::nodeParentIndex(int nodeIndex) const
{
    if (nodeIndex < 0 || nodeIndex >= static_cast<int>(m_nodes.size())) {
        return -1;
    }
    return m_nodes[static_cast<size_t>(nodeIndex)].parentIndex;
}

glm::mat4 Animator::nodeGlobalTransform(int nodeIndex) const
{
    if (nodeIndex < 0 || nodeIndex >= static_cast<int>(m_globals.size())) {
        return glm::mat4{1.0F}; // never updated yet / out of range
    }
    return m_globals[static_cast<size_t>(nodeIndex)];
}

} // namespace engine
