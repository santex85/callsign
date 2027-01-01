#include "callsign/contracts/body_shape.hpp"

#include <stdexcept>

#include "callsign/data/loader.hpp"
#include "doctest/doctest.h"

using namespace callsign;

namespace {
const BodyShapes& body() {
    static const BodyShapes shapes = make_data()->load_catalog(CALLSIGN_DATA_DIR).body;
    return shapes;
}
}  // namespace

TEST_CASE("незаданные размеры тела это ошибка") {
    BodyShapes shapes;
    CHECK_THROWS_AS(shapes.at(Stance::Prone, true), std::out_of_range);
    shapes.set(Stance::Prone, true, {0.3f, 0.2f, 0.4f, 0.2f, 0.8f});
    CHECK(shapes.at(Stance::Prone, true).top_m == 0.4f);
    CHECK_FALSE(shapes.contains(Stance::Prone, false));
    CHECK_FALSE(shapes.contains(Stance::Crouching, true));
}

TEST_CASE("размеры тела не противоречат друг другу") {
    for (const Stance stance : {Stance::Standing, Stance::Crouching, Stance::Prone}) {
        const BodyShape hidden = body().at(stance, false), raised = body().at(stance, true);
        for (const BodyShape& shape : {hidden, raised}) {
            CHECK(shape.muzzle_m > 0.0f);
            CHECK(shape.muzzle_m < shape.eye_m);
            CHECK(shape.eye_m < shape.top_m);
        }
        CHECK(raised.top_m > hidden.top_m);
    }
    CHECK(body().at(Stance::Prone, true).top_m < body().at(Stance::Crouching, false).top_m);
    CHECK(body().at(Stance::Crouching, true).top_m < body().at(Stance::Standing, false).top_m);
}

TEST_CASE("окоп 1,1 м с бруствером 0,55 м скрывает стоящего, а поднявшийся видит и стреляет поверх") {
    Pose pose;
    pose.position = {0, 0, -1.1f};
    const float parapet = 0.55f;
    CHECK(top_position(body(), pose).z < parapet);
    pose.exposed = true;
    CHECK(eye_position(body(), pose).z > parapet);
    CHECK(muzzle_position(body(), pose).z > parapet);
}
