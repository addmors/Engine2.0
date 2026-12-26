#include "ModelImport.hpp"

#include <algorithm>
#include <filesystem>
#include <format>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

#include <assimp/Importer.hpp>
#include <assimp/DefaultIOSystem.h>
#include <assimp/config.h>
#include <assimp/material.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

#include <stdexcept>

namespace engine {

namespace {

// Assimp also opens sidecars (for example OBJ materials and glTF buffers).
class PackageIO final : public Assimp::IOSystem {
public:
    explicit PackageIO(const FileFilter& filter) : m_filter(filter) {}
    bool Exists(const char* path) const override
    {
        return m_filter(path) && m_files.Exists(path);
    }
    Assimp::IOStream* Open(const char* path, const char* mode) override
    {
        return mode && mode[0] == 'r' && !std::string_view{mode}.contains('+') && m_filter(path)
            ? m_files.Open(path, mode) : nullptr;
    }
    char getOsSeparator() const override { return m_files.getOsSeparator(); }
    void Close(Assimp::IOStream* stream) override { m_files.Close(stream); }
private:
    Assimp::DefaultIOSystem m_files;
    const FileFilter& m_filter;
};

glm::mat4 toGlm(const aiMatrix4x4& m)
{
    return {
        m.a1, m.b1, m.c1, m.d1,
        m.a2, m.b2, m.c2, m.d2,
        m.a3, m.b3, m.c3, m.d3,
        m.a4, m.b4, m.c4, m.d4,
    };
}

glm::vec3 toGlm(const aiVector3D& v) { return {v.x, v.y, v.z}; }

glm::quat toGlm(const aiQuaternion& q) { return {q.w, q.x, q.y, q.z}; }

// Mixamo rigs export their animation channels with the controller prefix —
// "mixamorig:Hips" with the colon naming, "mixamorig_Hips" with the underscore
// one — while the skeleton nodes of the base rig (and of every hand-authored
// clip) use bare names ("Hips"). The Animator matches channels -> flat nodes
// strictly by name, so an unstripped channel binds to nothing and the
// character freezes in a T-pose. Normalize every channel name to the bare
// bone name at load; non-Mixamo names pass through unchanged.
std::string stripMixamorigPrefix(std::string_view name)
{
    constexpr std::string_view colonPrefix = "mixamorig:";
    constexpr std::string_view underscorePrefix = "mixamorig_";
    if (name.starts_with(colonPrefix)) {
        return std::string{name.substr(colonPrefix.size())};
    }
    if (name.starts_with(underscorePrefix)) {
        return std::string{name.substr(underscorePrefix.size())};
    }
    return std::string{name};
}

// Scatters a bone weight into the top-4 slots of the vertex.
void addWeight(Vertex& vertex, int boneId, float weight)
{
    for (int i = 0; i < 4; ++i) {
        if (vertex.boneWeights[i] == 0.0F) {
            vertex.boneIds[i] = boneId;
            vertex.boneWeights[i] = weight;
            return;
        }
    }

    // All four slots taken: replace the least influential weight.
    const auto smallest = std::min_element(vertex.boneWeights.begin(), vertex.boneWeights.end());
    if (weight > *smallest) {
        vertex.boneIds[static_cast<size_t>(std::distance(vertex.boneWeights.begin(), smallest))] = boneId;
        *smallest = weight;
    }
}

Mesh processMesh(const aiMesh& mesh, ImportedModel& model);

ModelNode processNode(const aiNode& node, const aiScene& scene, ImportedModel& model)
{
    ModelNode out;
    out.name = stripMixamorigPrefix(node.mName.C_Str());
    out.transformation = toGlm(node.mTransformation);
    out.meshIndices.reserve(node.mNumMeshes);

    model.m_meshes.reserve(model.m_meshes.size() + node.mNumMeshes);
    for (unsigned i = 0; i < node.mNumMeshes; ++i) {
        out.meshIndices.push_back(static_cast<unsigned>(model.m_meshes.size()));
        model.m_meshes.push_back(processMesh(*scene.mMeshes[node.mMeshes[i]], model));
    }

    out.children.reserve(node.mNumChildren);
    for (unsigned i = 0; i < node.mNumChildren; ++i) {
        out.children.push_back(processNode(*node.mChildren[i], scene, model));
    }
    return out;
}

Mesh processMesh(const aiMesh& mesh, ImportedModel& model)
{
    Mesh out;
    out.name = mesh.mName.C_Str();
    out.materialIndex = mesh.mMaterialIndex;

    out.vertices.reserve(mesh.mNumVertices);
    for (unsigned i = 0; i < mesh.mNumVertices; ++i) {
        Vertex v;
        v.position = toGlm(mesh.mVertices[i]);
        v.normal = mesh.HasNormals() ? toGlm(mesh.mNormals[i]) : glm::vec3{0.0F, 1.0F, 0.0F};
        if (mesh.HasTextureCoords(0)) {
            v.uv = {mesh.mTextureCoords[0][i].x, mesh.mTextureCoords[0][i].y};
        }
        if (mesh.HasTangentsAndBitangents()) {
            v.tangent = toGlm(mesh.mTangents[i]);
        }
        out.vertices.push_back(v);
    }

    out.indices.reserve(static_cast<size_t>(mesh.mNumFaces) * 3);
    for (unsigned i = 0; i < mesh.mNumFaces; ++i) {
        const aiFace& face = mesh.mFaces[i];
        out.indices.insert(out.indices.end(), face.mIndices, face.mIndices + face.mNumIndices);
    }

    for (unsigned b = 0; b < mesh.mNumBones; ++b) {
        const aiBone& bone = *mesh.mBones[b];

        const auto boneName = stripMixamorigPrefix(bone.mName.C_Str());
        const int boneId = model.m_bones.try_emplace(boneName,
            BoneInfo{static_cast<int>(model.m_bones.size()), toGlm(bone.mOffsetMatrix)}).first->second.id;

        for (unsigned w = 0; w < bone.mNumWeights; ++w) {
            const aiVertexWeight& weight = bone.mWeights[w];
            addWeight(out.vertices[weight.mVertexId], boneId, weight.mWeight);
        }
    }

    return out;
}

void readMaterials(const aiScene& scene, ImportedModel& model)
{
    model.m_materials.reserve(scene.mNumMaterials);
    for (unsigned i = 0; i < scene.mNumMaterials; ++i) {
        const aiMaterial& material = *scene.mMaterials[i];

        const auto pickTexture = [&model, &scene, &material](aiTextureType type) {
            aiString path;
            if (material.GetTexture(type, 0, &path) == aiReturn_SUCCESS) {
                std::string value = path.C_Str();
                if (const auto* image = scene.GetEmbeddedTexture(value.c_str())) {
                    if (image->mHeight == 0 && image->pcData) {
                        model.m_embedded.try_emplace(value, reinterpret_cast<const char*>(image->pcData), image->mWidth);
                    }
                    return value;
                }
                // Drop URI/relative prefixes that collada/fbx sometimes carry.
                const size_t scheme = value.find("://");
                if (scheme != std::string::npos) {
                    value = value.substr(scheme + 3);
                    if (value.size() >= 3 && value[0] == '/' && value[2] == ':') { value.erase(0, 1); }
                }
                return std::filesystem::path{value}.generic_string();
            }
            return std::string{};
        };

        ImportedModel::Material out;
        out.name = material.GetName().C_Str();
        out.diffuse = pickTexture(aiTextureType_DIFFUSE);
        out.normal = pickTexture(aiTextureType_NORMALS);
        out.specular = pickTexture(aiTextureType_SPECULAR);
        model.m_materials.push_back(std::move(out));
    }
}

void readAnimations(const aiScene& scene, std::vector<Animation>& clips)
{
    clips.reserve(clips.size() + scene.mNumAnimations);
    for (unsigned a = 0; a < scene.mNumAnimations; ++a) {
        const aiAnimation& anim = *scene.mAnimations[a];

        Animation out;
        out.name = anim.mName.C_Str();
        out.duration = static_cast<float>(anim.mDuration);
        out.ticksPerSecond = anim.mTicksPerSecond != 0.0 ? static_cast<float>(anim.mTicksPerSecond) : 25.0F;
        out.channels.reserve(anim.mNumChannels);

        for (unsigned c = 0; c < anim.mNumChannels; ++c) {
            const aiNodeAnim& channel = *anim.mChannels[c];

            BoneChannel boneChannel;
            boneChannel.boneName = stripMixamorigPrefix(channel.mNodeName.C_Str());

            boneChannel.positions.reserve(channel.mNumPositionKeys);
            for (unsigned k = 0; k < channel.mNumPositionKeys; ++k) {
                boneChannel.positions.push_back({static_cast<float>(channel.mPositionKeys[k].mTime),
                    toGlm(channel.mPositionKeys[k].mValue)});
            }

            boneChannel.rotations.reserve(channel.mNumRotationKeys);
            for (unsigned k = 0; k < channel.mNumRotationKeys; ++k) {
                boneChannel.rotations.push_back({static_cast<float>(channel.mRotationKeys[k].mTime),
                    toGlm(channel.mRotationKeys[k].mValue)});
            }

            boneChannel.scalings.reserve(channel.mNumScalingKeys);
            for (unsigned k = 0; k < channel.mNumScalingKeys; ++k) {
                boneChannel.scalings.push_back({static_cast<float>(channel.mScalingKeys[k].mTime),
                    toGlm(channel.mScalingKeys[k].mValue)});
            }

            out.channels.push_back(std::move(boneChannel));
        }

        clips.push_back(std::move(out));
    }
}

const aiScene& readScene(Assimp::Importer& importer, const std::filesystem::path& file,
                         const FileFilter& allowRead, unsigned flags)
{
    importer.SetIOHandler(new PackageIO(allowRead));
    // COLLADA declares its unit in <unit meter="..."> (the Maya rigs here use
    // 0.01). By default assimp bakes that into a scale on the root node, which
    // splits the scene in two spaces: node transforms come out in meters while
    // vertices, skin offset matrices and animation channels stay in the file's
    // centimeters. Every consumer then needs an S(100) fudge to glue the two
    // back together. Ignoring the unit keeps the whole scene in one space —
    // the rig's own centimeters — so palette = global * inverseBind directly.
    // (Draw-time modelToWorld already carries whatever scale the caller wants.)
    importer.SetPropertyBool(AI_CONFIG_IMPORT_COLLADA_IGNORE_UNIT_SIZE, true);
    const auto* scene = importer.ReadFile(file.generic_string(), flags);
    if (!scene) {
        throw std::runtime_error(std::format("Assimp failed to parse {}: {}", file.string(), importer.GetErrorString()));
    }
    return *scene;
}
} // namespace

ImportedModel importScene(const std::filesystem::path& file, const FileFilter& allowRead)
{
    Assimp::Importer importer;
    // Flag set mirrors the working 2017 loader: notably WITHOUT
    // JoinIdenticalVertices/LimitBoneWeights — with those, assimp 6.0.6 breaks
    // COLLADA weight->vertex references and limbs turn into rubber.
    const auto& scene = readScene(importer, file, allowRead,
        static_cast<unsigned>(aiProcess_Triangulate | aiProcess_FlipUVs | aiProcess_CalcTangentSpace
            | aiProcess_GenSmoothNormals | aiProcess_GenBoundingBoxes));

    if ((scene.mFlags & AI_SCENE_FLAGS_INCOMPLETE) != 0 || !scene.mRootNode) {
        throw std::runtime_error("Incomplete scene: " + file.string());
    }
    ImportedModel model;
    model.m_sourceDir = file.parent_path();
    model.m_root = processNode(*scene.mRootNode, scene, model);
    readMaterials(scene, model);
    readAnimations(scene, model.m_animations);
    return model;
}

void importClips(const std::filesystem::path& file, const FileFilter& allowRead, std::vector<Animation>& clips)
{
    Assimp::Importer importer;
    const auto before = clips.size();
    readAnimations(readScene(importer, file, allowRead, 0), clips);
    if (clips.size() == before) { throw std::runtime_error("No animation in " + file.string()); }
}
} // namespace engine
