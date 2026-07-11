#include <gtest/gtest.h>

#include <memory>

#include "engine/modules/material/MaterialModule.h"
#include "engine/modules/material/MaterialClassifier.h"

using namespace engine;

namespace {

// Axis-aligned box centred at origin with the given half-extents (y is up).
Mesh makeBox(float hx, float hy, float hz) {
    Mesh m;
    for (int i = 0; i < 8; ++i)
        m.verts.emplace_back((i & 1 ? hx : -hx), (i & 2 ? hy : -hy), (i & 4 ? hz : -hz));
    m.centroid = Eigen::Vector3f::Zero();
    return m;
}

MaterialRequest req(const Mesh& mesh, std::string crop = "") {
    return MaterialRequest{mesh, std::move(crop)};
}

// A test-only classifier that returns a fixed reading — proves MaterialModule delegates.
struct FixedClassifier : MaterialClassifier {
    MaterialProps props;
    explicit FixedClassifier(MaterialProps p) : props(std::move(p)) {}
    Result<MaterialProps> classify(const MaterialRequest&, const Context&) const override {
        return Result<MaterialProps>::ok(props);
    }
};

}  // namespace

TEST(Material, PresetsAreSensible) {
    EXPECT_EQ(material_preset("wood").material_name, "wood");
    EXPECT_GT(material_preset("metal").density_kg_m3, material_preset("wood").density_kg_m3);
    EXPECT_EQ(material_preset("nonsense").material_name, "unknown");  // unknown fallback
}

TEST(Material, HeuristicClassifiesLargeFlatAsStaticWood) {
    Context ctx;
    MaterialModule mod;  // default heuristic
    auto r = mod.run(req(makeBox(0.5f, 0.025f, 0.32f)), ctx);  // 1.0 x 0.05 x 0.64 m table
    ASSERT_TRUE(r);
    EXPECT_TRUE(r.value().is_static);
    EXPECT_EQ(r.value().material_name, "wood");
    EXPECT_NEAR(r.value().density_kg_m3, 700.0f, 1e-3);
}

TEST(Material, HeuristicClassifiesSmallObjectAsDynamicCeramic) {
    Context ctx;
    MaterialModule mod;
    auto r = mod.run(req(makeBox(0.04f, 0.05f, 0.04f)), ctx);   // 0.08 x 0.10 x 0.08 m mug
    ASSERT_TRUE(r);
    EXPECT_FALSE(r.value().is_static);
    EXPECT_EQ(r.value().material_name, "ceramic");
    EXPECT_GT(r.value().friction, 0.0f);
}

TEST(Material, HeuristicIsDeterministic) {
    Context ctx;
    HeuristicMaterialClassifier h;
    auto a = h.classify(req(makeBox(0.04f, 0.05f, 0.04f)), ctx);
    auto b = h.classify(req(makeBox(0.04f, 0.05f, 0.04f)), ctx);
    ASSERT_TRUE(a); ASSERT_TRUE(b);
    EXPECT_EQ(a.value().material_name, b.value().material_name);
    EXPECT_FLOAT_EQ(a.value().density_kg_m3, b.value().density_kg_m3);
}

TEST(Material, EmptyMeshIsAnError) {
    Context ctx;
    MaterialModule mod;
    auto r = mod.run(req(Mesh{}), ctx);
    EXPECT_FALSE(r);
}

TEST(Material, ModuleDelegatesToInjectedClassifier) {
    Context ctx;
    MaterialProps fake = material_preset("metal");
    fake.confidence = 0.99f;
    auto mod = MaterialModule(std::make_shared<FixedClassifier>(fake));
    auto r = mod.run(req(makeBox(0.04f, 0.05f, 0.04f)), ctx);  // geometry says ceramic...
    ASSERT_TRUE(r);
    EXPECT_EQ(r.value().material_name, "metal");               // ...but the classifier wins
    EXPECT_FLOAT_EQ(r.value().confidence, 0.99f);
}

TEST(Material, VlmParsesCannedReply) {
    Context ctx;
    VlmMaterialClassifier::Transport t = [](const std::string&, const std::string&) {
        return Result<std::string>::ok(
            "{\"material\":\"glass\",\"density_kg_m3\":2500,\"friction\":0.33,"
            "\"restitution\":0.2,\"is_static\":false,\"confidence\":0.88}");
    };
    VlmMaterialClassifier vlm(t);
    auto r = vlm.classify(req(makeBox(0.04f, 0.05f, 0.04f), "crop.png"), ctx);
    ASSERT_TRUE(r);
    EXPECT_EQ(r.value().material_name, "glass");
    EXPECT_NEAR(r.value().density_kg_m3, 2500.0f, 1e-3);
    EXPECT_NEAR(r.value().friction, 0.33f, 1e-4);
    EXPECT_NEAR(r.value().confidence, 0.88f, 1e-4);
    EXPECT_FALSE(r.value().is_static);
}

TEST(Material, VlmFallsBackToHeuristicOnTransportError) {
    Context ctx;
    VlmMaterialClassifier::Transport t = [](const std::string&, const std::string&) {
        return Result<std::string>::err("vlm", "network down", 7);
    };
    VlmMaterialClassifier vlm(t);
    const Mesh mug = makeBox(0.04f, 0.05f, 0.04f);
    auto r = vlm.classify(req(mug, "crop.png"), ctx);
    ASSERT_TRUE(r);                                            // still succeeds
    HeuristicMaterialClassifier h;                            // == the heuristic reading
    auto expected = h.classify(req(mug), ctx);
    ASSERT_TRUE(expected);
    EXPECT_EQ(r.value().material_name, expected.value().material_name);
    EXPECT_FLOAT_EQ(r.value().density_kg_m3, expected.value().density_kg_m3);
}

TEST(Material, VlmFallsBackWhenReplyMissingDensity) {
    Context ctx;
    VlmMaterialClassifier::Transport t = [](const std::string&, const std::string&) {
        return Result<std::string>::ok("{\"material\":\"glass\"}");   // no density -> unparseable
    };
    VlmMaterialClassifier vlm(t);
    auto r = vlm.classify(req(makeBox(0.5f, 0.025f, 0.32f), "crop.png"), ctx);
    ASSERT_TRUE(r);
    EXPECT_EQ(r.value().material_name, "wood");                // heuristic: large flat table
    EXPECT_TRUE(r.value().is_static);
}
