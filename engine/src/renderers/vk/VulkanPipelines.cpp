#include "VulkanPipelines.hpp"
#include "VulkanShaderContract.hpp"
#include <array>
#include <fstream>
#include <stdexcept>

namespace engine::vulkan
{
namespace
{
vk::UniqueShaderModule shader(vk::Device device, const char *file)
{
    const auto path = std::string(CANDY_VK_SHADERS_DIR) + "/" + file;
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input)
    {
        throw std::runtime_error("Cannot open SPIR-V: " + path);
    }
    const auto size = static_cast<std::streamsize>(input.tellg());
    if (size <= 0 || size % 4 != 0)
    {
        throw std::runtime_error("Invalid SPIR-V size: " + path);
    }
    std::vector<uint32_t> words(static_cast<size_t>(size) / 4);
    input.seekg(0);
    if (!input.read(reinterpret_cast<char *>(words.data()), size))
    {
        throw std::runtime_error("Cannot read SPIR-V: " + path);
    }
    return device.createShaderModuleUnique(vk::ShaderModuleCreateInfo{}.setCode(words));
}

} // namespace
VulkanPipelines::VulkanPipelines(vk::Device device, vk::Format format, vk::DescriptorSetLayout descriptorLayout,
                                 vk::DescriptorSetLayout maskLayout, bool nonSolid)
{
    const auto push = vk::PushConstantRange{vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0,
                                            sizeof(DrawConstants)};
    m_layout = device.createPipelineLayoutUnique(
        vk::PipelineLayoutCreateInfo{}.setSetLayouts(descriptorLayout).setPushConstantRanges(push));
    const auto vertex = shader(device, "static.vert.spv");
    const auto fragment = shader(device, "static.frag.spv");
    const std::array stages{vk::PipelineShaderStageCreateInfo{}
                                .setStage(vk::ShaderStageFlagBits::eVertex)
                                .setModule(*vertex)
                                .setPName("main"),
                            vk::PipelineShaderStageCreateInfo{}
                                .setStage(vk::ShaderStageFlagBits::eFragment)
                                .setModule(*fragment)
                                .setPName("main")};
    const auto binding = vk::VertexInputBindingDescription{0, sizeof(Vertex), vk::VertexInputRate::eVertex};
    const std::array attributes{
        vk::VertexInputAttributeDescription{0, 0, vk::Format::eR32G32B32Sfloat, offsetof(Vertex, position)},
        vk::VertexInputAttributeDescription{1, 0, vk::Format::eR32G32Sfloat, offsetof(Vertex, uv)},
        vk::VertexInputAttributeDescription{2, 0, vk::Format::eR32G32B32Sfloat, offsetof(Vertex, normal)},
        vk::VertexInputAttributeDescription{3, 0, vk::Format::eR32G32B32Sfloat, offsetof(Vertex, tangent)},
        vk::VertexInputAttributeDescription{4, 0, vk::Format::eR32G32B32A32Sint, offsetof(Vertex, boneIds)},
        vk::VertexInputAttributeDescription{5, 0, vk::Format::eR32G32B32A32Sfloat, offsetof(Vertex, boneWeights)}};
    auto vertexInput =
        vk::PipelineVertexInputStateCreateInfo{}.setVertexBindingDescriptions(binding).setVertexAttributeDescriptions(
            attributes);
    auto assembly = vk::PipelineInputAssemblyStateCreateInfo{}.setTopology(vk::PrimitiveTopology::eTriangleList);
    const auto viewport = vk::PipelineViewportStateCreateInfo{}.setViewportCount(1).setScissorCount(1);
    auto raster = vk::PipelineRasterizationStateCreateInfo{}
                      .setPolygonMode(vk::PolygonMode::eFill)
                      .setCullMode(vk::CullModeFlagBits::eBack)
                      .setFrontFace(vk::FrontFace::eCounterClockwise)
                      .setLineWidth(1.0f);
    const auto samples = vk::PipelineMultisampleStateCreateInfo{}.setRasterizationSamples(vk::SampleCountFlagBits::e1);
    auto attachment = vk::PipelineColorBlendAttachmentState{}.setColorWriteMask(
        vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG | vk::ColorComponentFlagBits::eB |
        vk::ColorComponentFlagBits::eA);
    auto blend = vk::PipelineColorBlendStateCreateInfo{}.setAttachments(attachment);
    const std::array dynamicStates{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
    const auto dynamic = vk::PipelineDynamicStateCreateInfo{}.setDynamicStates(dynamicStates);
    auto rendering = vk::PipelineRenderingCreateInfo{}
                         .setColorAttachmentFormats(format)
                         .setDepthAttachmentFormat(vk::Format::eD32Sfloat)
                         .setStencilAttachmentFormat(vk::Format::eUndefined);
    auto depthState =
        vk::PipelineDepthStencilStateCreateInfo{}.setDepthTestEnable(true).setDepthWriteEnable(true).setDepthCompareOp(
            vk::CompareOp::eLess);
    auto pipelineInfo = vk::GraphicsPipelineCreateInfo{}
                            .setPNext(&rendering)
                            .setStages(stages)
                            .setPVertexInputState(&vertexInput)
                            .setPInputAssemblyState(&assembly)
                            .setPViewportState(&viewport)
                            .setPRasterizationState(&raster)
                            .setPMultisampleState(&samples)
                            .setPColorBlendState(&blend)
                            .setPDynamicState(&dynamic)
                            .setPDepthStencilState(&depthState)
                            .setLayout(*m_layout);
    m_pipeline = device.createGraphicsPipelineUnique(nullptr, pipelineInfo).value;
    // All pipelines share the descriptor/push-constant contract.
    const auto shadowVertex = shader(device, "shadow.vert.spv");
    const auto shadowStage = vk::PipelineShaderStageCreateInfo{}
                                 .setStage(vk::ShaderStageFlagBits::eVertex)
                                 .setModule(*shadowVertex)
                                 .setPName("main");
    raster.setCullMode(vk::CullModeFlagBits::eNone)
        .setDepthBiasEnable(true)
        .setDepthBiasSlopeFactor(1.75F)
        .setDepthBiasConstantFactor(1.0F);
    rendering.setDepthAttachmentFormat(vk::Format::eD32Sfloat).setStencilAttachmentFormat(vk::Format::eUndefined);
    rendering.setColorAttachmentCount(0).setPColorAttachmentFormats(nullptr);
    blend.setAttachmentCount(0).setPAttachments(nullptr);
    pipelineInfo.setStages(shadowStage);
    m_shadowPipeline = device.createGraphicsPipelineUnique(nullptr, pipelineInfo).value;
    rendering.setColorAttachmentFormats(format);
    rendering.setDepthAttachmentFormat(vk::Format::eD32Sfloat).setStencilAttachmentFormat(vk::Format::eUndefined);
    raster.setCullMode(vk::CullModeFlagBits::eBack).setDepthBiasEnable(false);
    const auto overlayVertex = shader(device, "overlay.vert.spv"), overlayFragment = shader(device, "overlay.frag.spv");
    const std::array overlayStages{vk::PipelineShaderStageCreateInfo{}
                                       .setStage(vk::ShaderStageFlagBits::eVertex)
                                       .setModule(*overlayVertex)
                                       .setPName("main"),
                                   vk::PipelineShaderStageCreateInfo{}
                                       .setStage(vk::ShaderStageFlagBits::eFragment)
                                       .setModule(*overlayFragment)
                                       .setPName("main")};
    pipelineInfo.setStages(overlayStages);
    // Overlay shaders consume only position; avoid unused-attribute validation warnings.
    vertexInput.setVertexAttributeDescriptions(attributes.front());
    // Keep the composed scene opaque when sampled by ImGui.
    attachment.setBlendEnable(true)
        .setSrcColorBlendFactor(vk::BlendFactor::eSrcAlpha)
        .setDstColorBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha)
        .setColorBlendOp(vk::BlendOp::eAdd)
        .setSrcAlphaBlendFactor(vk::BlendFactor::eOne)
        .setDstAlphaBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha)
        .setAlphaBlendOp(vk::BlendOp::eAdd);
    blend.setAttachments(attachment);
    depthState.setDepthTestEnable(false).setDepthWriteEnable(false);
    m_colliderPipeline = device.createGraphicsPipelineUnique(nullptr, pipelineInfo).value;
    depthState.setDepthTestEnable(true);
    if (nonSolid)
    {
        raster.setPolygonMode(vk::PolygonMode::eLine);
    }
    else
    {
        assembly.setTopology(vk::PrimitiveTopology::eLineList);
        raster.setCullMode(vk::CullModeFlagBits::eNone)
            .setDepthBiasEnable(true)
            .setDepthBiasSlopeFactor(1.75F)
            .setDepthBiasConstantFactor(1.0F);
    }
    m_wirePipeline = device.createGraphicsPipelineUnique(nullptr, pipelineInfo).value;
    raster.setPolygonMode(vk::PolygonMode::eFill).setCullMode(vk::CullModeFlagBits::eBack).setDepthBiasEnable(false);
    assembly.setTopology(vk::PrimitiveTopology::eTriangleList);
    const std::array editorAttributes{attributes[0]};
    vertexInput.setVertexAttributeDescriptions(editorAttributes);
    const auto editorVertex = shader(device, "editor.vert.spv"), pickFragment = shader(device, "editor_pick.frag.spv"),
               outlineFragment = shader(device, "editor_outline.frag.spv");
    std::array editorStages{vk::PipelineShaderStageCreateInfo{}
                                .setStage(vk::ShaderStageFlagBits::eVertex)
                                .setModule(*editorVertex)
                                .setPName("main"),
                            vk::PipelineShaderStageCreateInfo{}
                                .setStage(vk::ShaderStageFlagBits::eFragment)
                                .setModule(*pickFragment)
                                .setPName("main")};
    pipelineInfo.setStages(editorStages);
    attachment.setBlendEnable(false);
    blend.setAttachments(attachment);
    depthState.setDepthTestEnable(true).setDepthWriteEnable(true);
    const std::array pickFormat{vk::Format::eR32Uint, vk::Format::eR32G32B32A32Sfloat};
    const std::array pickBlend{attachment, attachment};
    blend.setAttachments(pickBlend);
    rendering.setColorAttachmentFormats(pickFormat)
        .setDepthAttachmentFormat(vk::Format::eD32Sfloat)
        .setStencilAttachmentFormat(vk::Format::eUndefined);
    m_pickPipeline = device.createGraphicsPipelineUnique(nullptr, pipelineInfo).value;
    rendering.setColorAttachmentFormats(format)
        .setDepthAttachmentFormat(vk::Format::eD32Sfloat)
        .setStencilAttachmentFormat(vk::Format::eUndefined);
    const auto outlineRange = vk::PushConstantRange{vk::ShaderStageFlagBits::eFragment, 0, sizeof(int32_t)};
    m_compositeLayout = device.createPipelineLayoutUnique(
        vk::PipelineLayoutCreateInfo{}.setSetLayouts(maskLayout).setPushConstantRanges(outlineRange));
    const auto compositeVertex = shader(device, "editor_composite.vert.spv");
    editorStages[0].setModule(*compositeVertex);
    editorStages[1].setModule(*outlineFragment);
    pipelineInfo.setStages(editorStages).setLayout(*m_compositeLayout);
    vertexInput.setVertexBindingDescriptionCount(0).setVertexAttributeDescriptionCount(0);
    raster.setCullMode(vk::CullModeFlagBits::eNone);
    depthState.setDepthTestEnable(true).setDepthWriteEnable(false).setDepthCompareOp(vk::CompareOp::eLessOrEqual);
    attachment.setBlendEnable(true)
        .setSrcColorBlendFactor(vk::BlendFactor::eSrcAlpha)
        .setDstColorBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha)
        .setColorBlendOp(vk::BlendOp::eAdd)
        .setSrcAlphaBlendFactor(vk::BlendFactor::eOne)
        .setDstAlphaBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha)
        .setAlphaBlendOp(vk::BlendOp::eAdd);
    blend.setAttachments(attachment);
    m_outlinePipeline = device.createGraphicsPipelineUnique(nullptr, pipelineInfo).value;
    pipelineInfo.setLayout(*m_layout);
    rendering.setDepthAttachmentFormat(vk::Format::eD32Sfloat).setStencilAttachmentFormat(vk::Format::eUndefined);
    const auto skyVertex = shader(device, "sky.vert.spv"), skyFragment = shader(device, "sky.frag.spv");
    const std::array skyStages{vk::PipelineShaderStageCreateInfo{}
                                   .setStage(vk::ShaderStageFlagBits::eVertex)
                                   .setModule(*skyVertex)
                                   .setPName("main"),
                               vk::PipelineShaderStageCreateInfo{}
                                   .setStage(vk::ShaderStageFlagBits::eFragment)
                                   .setModule(*skyFragment)
                                   .setPName("main")};
    pipelineInfo.setStages(skyStages);
    vertexInput.setVertexBindingDescriptionCount(0).setVertexAttributeDescriptionCount(0);
    assembly.setTopology(vk::PrimitiveTopology::eTriangleList);
    raster.setPolygonMode(vk::PolygonMode::eFill).setCullMode(vk::CullModeFlagBits::eNone);
    depthState.setDepthTestEnable(false);
    attachment.setBlendEnable(false);
    blend.setAttachments(attachment);
    m_skyPipeline = device.createGraphicsPipelineUnique(nullptr, pipelineInfo).value;
}
} // namespace engine::vulkan
