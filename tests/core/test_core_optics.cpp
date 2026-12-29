#include "koma_optics.hpp"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::cerr << "CHECK FAILED at line " << __LINE__ << ": " #cond << "\n"; \
        std::exit(1); \
    } \
} while (0)

namespace fs = std::filesystem;
using namespace koma::optics;

static void writeBE32(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
}

static void writeBEDouble(std::vector<uint8_t>& buf, double d) {
    uint64_t u = 0;
    std::memcpy(&u, &d, sizeof(double));
    writeBE32(buf, static_cast<uint32_t>(u >> 32));
    writeBE32(buf, static_cast<uint32_t>(u & 0xFFFFFFFFULL));
}

static void testDngOpcodeList() {
    // Build a synthetic DNG OpcodeList3 with:
    //   1) WarpRectilinear (3 planes: R, G, B with radial barrel distortion + slight TCA)
    //   2) FixVignetteRadial (5 even-order radial terms brightening corners)
    std::vector<uint8_t> op;
    writeBE32(op, 2); // 2 opcodes

    // Opcode 1: WarpRectilinear (3 planes)
    std::vector<uint8_t> warp;
    writeBE32(warp, 3);
    // Plane 0 (Red): slight outward TCA relative to G
    for (double v : {1.0004, -0.045, 0.012, 0.0, 0.0, 0.0}) writeBEDouble(warp, v);
    // Plane 1 (Green)
    for (double v : {1.0000, -0.045, 0.012, 0.0, 0.0, 0.0}) writeBEDouble(warp, v);
    // Plane 2 (Blue): slight inward TCA relative to G
    for (double v : {0.9995, -0.045, 0.012, 0.0, 0.0, 0.0}) writeBEDouble(warp, v);
    writeBEDouble(warp, 0.5); // cx
    writeBEDouble(warp, 0.5); // cy

    writeBE32(op, 1); // Opcode ID 1
    writeBE32(op, 0x01030000);
    writeBE32(op, 0);
    writeBE32(op, static_cast<uint32_t>(warp.size()));
    op.insert(op.end(), warp.begin(), warp.end());

    // Opcode 3: FixVignetteRadial
    std::vector<uint8_t> vig;
    for (double v : {0.35, 0.18, 0.05, 0.0, 0.0, 0.5, 0.5}) writeBEDouble(vig, v);
    writeBE32(op, 3); // Opcode ID 3
    writeBE32(op, 0x01030000);
    writeBE32(op, 0);
    writeBE32(op, static_cast<uint32_t>(vig.size()));
    op.insert(op.end(), vig.begin(), vig.end());

    OpticalProfile prof;
    CHECK(parseDngOpcodeList(op.data(), op.size(), prof));
    CHECK(prof.matched);
    CHECK(prof.source == "embedded_dng");
    CHECK(prof.distortion.model == DistortionModel::DngWarp);
    CHECK(prof.vignette.model == VignetteModel::DngRadial);
    CHECK(prof.tca.model == TcaModel::DngWarp3);

    // Check distortion pulls barrel corners inward (|outU| < |u|)
    double outU = 0, outV = 0;
    prof.evalDistortion(0.8, 0.8, 3000, 2000, outU, outV);
    CHECK(outU > 0.70 && outU < 0.79);
    CHECK(outV > 0.70 && outV < 0.79);

    // Check vignetting gain is 1.0 at center and ~1.58 at corner
    float gCenter = prof.evalVignetteGain(1500, 1000, 3000, 2000);
    float gCorner = prof.evalVignetteGain(2999, 1999, 3000, 2000);
    CHECK(std::fabs(gCenter - 1.0f) < 1e-3f);
    CHECK(gCorner > 1.50f && gCorner < 1.65f);

    // Check TCA shifts Red slightly outward and Blue slightly inward
    double rx, ry, bx, by;
    prof.evalTcaCoord(2700, 1000, 3000, 2000, 0, rx, ry);
    prof.evalTcaCoord(2700, 1000, 3000, 2000, 2, bx, by);
    CHECK(rx > 2700.2 && bx < 2699.8);
    std::cout << "[PASS] DNG OpcodeList3 WarpRectilinear + FixVignetteRadial + 3-plane TCA\n";
}

static void testUserLcpParser() {
    const std::string lcp = R"XML(
<x:xmpmeta xmlns:x="adobe:ns:meta/">
 <rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#">
  <rdf:Description xmlns:stCamera="http://ns.adobe.com/photoshop/1.0/camera-profile"
    stCamera:Lens="Test Lens 35mm F1.4"
    stCamera:FocalLength="35.0"
    stCamera:ApertureValue="1.0">
   <rdf:Bag>
    <rdf:li>
     <rdf:Description stCamera:FocalLength="35.0" stCamera:ApertureValue="1.0">
      <stCamera:PerspectiveModel stCamera:FocalLengthX="0.97" stCamera:FocalLengthY="0.97"
        stCamera:ImageXCenter="0.5" stCamera:ImageYCenter="0.5"
        stCamera:RadialDistortParam1="-0.08" stCamera:RadialDistortParam2="0.02">
       <stCamera:VignetteModel stCamera:VignetteModelParam1="-0.6" stCamera:VignetteModelParam2="0.1"/>
       <stCamera:ChromaticRedGreenModel stCamera:ScaleFactor="1.0005"/>
       <stCamera:ChromaticBlueGreenModel stCamera:ScaleFactor="0.9996"/>
      </stCamera:PerspectiveModel>
     </rdf:Description>
    </rdf:li>
   </rdf:Bag>
  </rdf:Description>
 </rdf:RDF>
</x:xmpmeta>)XML";

    OpticalProfile prof;
    CHECK(parseLcpXmlString(lcp, "TestCam", "Test Lens 35mm F1.4", 35.0, 1.4, prof));
    CHECK(prof.matched && prof.source == "custom_lcp");
    CHECK(prof.distortion.model == DistortionModel::DngWarp);
    CHECK(prof.vignette.model == VignetteModel::LensfunPA);
    CHECK(prof.tca.model == TcaModel::Linear);
    CHECK(prof.approxDistortion < 0.0);
    CHECK(prof.approxVignette > 10.0);
    CHECK(prof.approxCaRed > 0.3 && prof.approxCaBlue < -0.2);
    std::cout << "[PASS] User .lcp XML parser (Brown-Conrady + Vignette + TCA)\n";
}

static void testLensfunDatabase() {
    auto t0 = std::chrono::steady_clock::now();
    LensfunDatabase db;
    auto overrideDB = std::getenv("KOMA_TEST_LENSDB");
    CHECK(db.loadDirectory(overrideDB ? overrideDB : KOMA_LENSDB_DIR));
    auto t1 = std::chrono::steady_clock::now();
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

    std::cout << "[INFO] Loaded Lensfun DB: " << db.cameraCount() << " cameras, "
              << db.lensCount() << " lenses in " << ms << " ms\n";
    CHECK(db.cameraCount() >= 1000);
    CHECK(db.lensCount() >= 1500);

    // 1. Canon RF 24-70mm F2.8L at 24mm (barrel) vs 70mm (pincushion)
    OpticalProfile rf24, rf70;
    CHECK(db.match("Canon EOS R5", "RF24-70mm F2.8 L IS USM", 24.0, 2.8, 1000.0, rf24));
    CHECK(db.match("Canon EOS R5", "RF24-70mm F2.8 L IS USM", 70.0, 2.8, 1000.0, rf70));
    CHECK(rf24.source == "lensfun");
    CHECK(rf24.distortion.model == DistortionModel::PTLens);
    CHECK(rf24.approxDistortion < 0.0);
    CHECK(rf70.approxDistortion > rf24.approxDistortion);
    std::cout << "  Canon RF 24-70@24mm: " << rf24.name << " dist=" << rf24.approxDistortion
              << " vig=" << rf24.approxVignette << "\n";

    // 2. Fujifilm XF23mmF2 R WR on X-T5 (APS-C crop match + PA vignetting + TCA)
    OpticalProfile xf23Open, xf23Stop;
    CHECK(db.match("FUJIFILM X-T5", "XF23mmF2 R WR", 23.0, 2.0, 1000.0, xf23Open));
    CHECK(db.match("FUJIFILM X-T5", "XF23mmF2 R WR", 23.0, 5.6, 1000.0, xf23Stop));
    CHECK(xf23Open.distortion.active() && xf23Open.vignette.active() && xf23Open.tca.active());
    CHECK(xf23Open.evalVignetteGain(2999, 1999, 3000, 2000) > xf23Stop.evalVignetteGain(2999, 1999, 3000, 2000));
    std::cout << "  Fuji XF23mmF2 f/2 vs f/5.6 corner gain: "
              << xf23Open.evalVignetteGain(2999, 1999, 3000, 2000) << " vs "
              << xf23Stop.evalVignetteGain(2999, 1999, 3000, 2000) << "\n";

    // 3. Sigma 28-70mm F2.8 DG DN on Sony ILCE-7CM2
    OpticalProfile sig28, sig70;
    CHECK(db.match("SONY ILCE-7CM2", "28-70mm F2.8 DG DN | Contemporary 021", 28.0, 2.8, 1000.0, sig28));
    CHECK(db.match("SONY ILCE-7CM2", "28-70mm F2.8 DG DN | Contemporary 021", 70.0, 2.8, 1000.0, sig70));
    CHECK(sig28.approxDistortion < 0.0 && sig70.approxDistortion > 0.0);
    std::cout << "  Sigma 28-70@28mm/70mm: " << sig28.name << " dist=" << sig28.approxDistortion
              << " / " << sig70.approxDistortion << "\n";

    // 4. Sony FE 24-70mm f/4 ZA OSS
    OpticalProfile sonyZa;
    CHECK(db.match("SONY ILCE-7M4", "FE 24-70mm F4 ZA OSS", 24.0, 4.0, 1000.0, sonyZa));
    CHECK(sonyZa.distortion.active() && sonyZa.tca.active());

    // 5. Nikon NIKKOR Z 24-70mm f/2.8 S
    OpticalProfile nikZ;
    CHECK(db.match("NIKON Z 8", "NIKKOR Z 24-70mm f/2.8 S", 24.0, 2.8, 1000.0, nikZ));
    CHECK(nikZ.distortion.active());

    // Optional developer fixture. CI and production devices never inspect personal photos.
    const char* arwPath=std::getenv("KOMA_TEST_ARW");
    if (arwPath && fs::exists(arwPath)) {
        ResolveContext ctx{&db, ""};
        OpticalProfile emb;
        CHECK(resolveOpticalProfile(ctx, arwPath, "SONY ILCE-7M5", "FE 24-70mm F2.8 GM II", 27.0, 9.0, 1000.0, emb));
        CHECK(emb.source == "embedded_sony");
        CHECK(emb.distortion.model == DistortionModel::RadialLut);
        CHECK(emb.vignette.model == VignetteModel::RadialGainLut);
        CHECK(emb.tca.model == TcaModel::RadialLut);
        std::cout << "  Real Sony ARW: " << emb.name
                  << " source=" << emb.source
                  << " dist=" << emb.approxDistortion
                  << " vig=" << emb.approxVignette
                  << " ca=" << emb.approxCaRed << "/" << emb.approxCaBlue << "\n";
    }

    std::cout << "[PASS] Lensfun DB matching, interpolation & waterfall tests\n";
}

int main() {
    testDngOpcodeList();
    testUserLcpParser();
    testLensfunDatabase();
    std::cout << "ALL CORE OPTICS TESTS PASSED\n";
    return 0;
}
