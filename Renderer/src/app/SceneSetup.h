#pragma once

// Side: CPU

#include "Options.h"

#include "thesis/core/Camera.h"
#include "thesis/core/Scene.h"
#include "thesis/encoding/Encoding.h"
#include "thesis/resolve/ShadingParams.h"
#include "thesis/voxel/VoxelModel.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace thesis::app {

// A scene ready for the GPU, with the facts that the panel and the results files show.
struct BuiltScene {
    core::Scene scene;
    std::string encoding;        // empty: the scene is not an encoded voxel model (the box field)
    std::uint32_t brickSize = 0; // voxels along one side of a brick; 0 for the box field
    std::uint32_t leafSize = 0;  // as asked for (--leaf-size); 0: one primitive per brick (or the box field)
    std::string details;         // one line for people, e.g. the size of the voxel grid
    std::uint64_t voxels = 0;
    encoding::MemoryReport memory; // size of every buffer
    double encodeSeconds = 0.0;
    nlohmann::json statistics;                // what the encoding reports about its data; null without encoding
    nlohmann::json analysis;                  // IEncoding::analyze; null until SceneSource::analyze fills it
    std::vector<encoding::BrickPlace> bricks; // the brick of each primitive; empty for the box field
    // The voxel model in bricks of `brickSize`, null for the box field. Shared, so the window can
    // read its bricks while the source builds the next scene on another thread.
    std::shared_ptr<const voxel::VoxelModel> model;
};

// What the program shows: the box field of step 0, or a voxel model (--model) that can be
// encoded in several ways and with several brick sizes. The voxel model is read once and kept
// in memory; build() regroups it into bricks of the wanted size and encodes it on request. That
// is what lets the window switch between encodings and brick sizes while it runs.
class SceneSource {
public:
    struct EncodingChoice {
        std::string name;
        std::string description;
        bool skipsEmptySpace = false; // see encoding::IEncoding
        std::string skippingTwin;
        bool splitsLeaves = false; // encoding::IEncoding::splitsLeaves
    };

    explicit SceneSource(const Options& options);

    [[nodiscard]] bool isVoxelModel() const { return model_ != nullptr; }
    // The .voxels file of the model; empty for the box field.
    [[nodiscard]] const std::filesystem::path& modelFile() const { return modelFile_; }
    // The encodings to choose from, in registration order. Empty for the box field.
    [[nodiscard]] const std::vector<EncodingChoice>& encodings() const { return encodings_; }
    // The settings of every encoding and the switches they make. Empty for the box field.
    [[nodiscard]] const encoding::EncodingChoices& encodingChoices() const { return choices_; }
    // Index into encodings() of the encoding called `name`. Throws std::invalid_argument if there is none.
    [[nodiscard]] std::size_t encodingIndex(const std::string& name) const;
    // Index into encodings() of the encoding named by --encoding, or else of the default encoding.
    [[nodiscard]] std::size_t initialEncoding() const { return initialEncoding_; }
    // The brick sizes to choose from. Empty for the box field.
    [[nodiscard]] const std::vector<std::uint32_t>& brickSizes() const { return brickSizes_; }
    // The brick size named by --brick-size, or else the brick size of the voxel file.
    [[nodiscard]] std::uint32_t initialBrickSize() const { return initialBrickSize_; }
    // The leaf size named by --leaf-size; 0: one primitive per brick.
    [[nodiscard]] std::uint32_t initialLeafSize() const { return initialLeafSize_; }

    // `encoding` is an index into encodings(), `brickSize` one of brickSizes() and `leafSize` one
    // of encoding::leafSizeChoices() (encoding::EncodeOptions::leafSize). All are ignored for the
    // box field. Throws std::invalid_argument for a leaf size the encoding cannot make.
    [[nodiscard]] BuiltScene build(std::size_t encoding, std::uint32_t brickSize, std::uint32_t leafSize);
    // The scene of the command line.
    [[nodiscard]] BuiltScene build() { return build(initialEncoding_, initialBrickSize_, initialLeafSize_); }
    // IEncoding::analyze of the encoding of `scene` on its voxel model: the numbers that are too
    // slow for every build, so only the window asks for them. Null for the box field.
    [[nodiscard]] nlohmann::json analyze(const BuiltScene& scene) const;

private:
    // The model in bricks of `brickSize`: the model of the file, or a regrouped copy of it.
    [[nodiscard]] std::shared_ptr<const voxel::VoxelModel> modelWithBricksOf(std::uint32_t brickSize);

    std::uint32_t gridSize_;
    std::uint32_t seed_;
    std::filesystem::path modelFile_;
    std::shared_ptr<const voxel::VoxelModel> model_;     // as it is in the file
    std::shared_ptr<const voxel::VoxelModel> regrouped_; // the last copy with another brick size
    encoding::EncodingRegistry registry_;
    std::vector<EncodingChoice> encodings_;
    encoding::EncodingChoices choices_{{}};
    std::size_t initialEncoding_ = 0;
    std::vector<std::uint32_t> brickSizes_;
    std::uint32_t initialBrickSize_ = 0;
    std::uint32_t initialLeafSize_ = 0;
};

// The voxels of the brick at `coordinate` (in bricks) of `model`, or nullptr when that brick is
// empty. For the ray walk of the window.
[[nodiscard]] const voxel::VoxelBrick* findBrick(const voxel::VoxelModel& model, glm::uvec3 coordinate);

// The voxel files (.voxels) in `directory`, sorted by name. Empty if the directory does not exist.
[[nodiscard]] std::vector<std::filesystem::path> listModels(const std::filesystem::path& directory);

// The camera at the start: the one that shows all of `bounds`, changed by --camera, or the exact
// camera of --exact-camera.
[[nodiscard]] core::OrbitCamera startCamera(const Options& options, const core::Bounds& bounds);

// How the frame is shaded at the start: --view, --scale-max, --log-scale, --warp-max, --light and
// --distance-range. Without --distance-range the distance view spans twice the camera distance.
// `warpSize`: the subgroup size of the GPU, used with --warp-max.
[[nodiscard]] resolve::ShadingParams startShading(const Options& options, const core::OrbitCamera& camera,
                                                  std::uint32_t warpSize);

// All encodings built into the program, in registration order. The tracers: TracerSetup.h.
[[nodiscard]] encoding::EncodingRegistry makeEncodingRegistry();

} // namespace thesis::app
