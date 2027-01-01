#include "callsign/contracts/body_shape.hpp"
#include "doctest/doctest.h"

using namespace callsign;

TEST_CASE("размеры тела не противоречат друг другу") {
    for (const Stance stance : {Stance::Standing, Stance::Crouching, Stance::Prone}) {
        const BodyShape hidden = body_shape(stance, false), raised = body_shape(stance, true);
        for (const BodyShape& shape : {hidden, raised}) {
            CHECK(shape.muzzle_m > 0.0f);
            CHECK(shape.muzzle_m < shape.eye_m);
            CHECK(shape.eye_m < shape.top_m);
        }
        CHECK(raised.top_m > hidden.top_m);
    }
    CHECK(body_shape(Stance::Prone, true).top_m < body_shape(Stance::Crouching, false).top_m);
    CHECK(body_shape(Stance::Crouching, true).top_m < body_shape(Stance::Standing, false).top_m);
}

TEST_CASE("окоп 1,1 м с бруствером 0,55 м скрывает стоящего, а поднявшийся видит и стреляет поверх") {
    Pose pose;
    pose.position = {0, 0, -1.1f};
    const float parapet = 0.55f;
    CHECK(top_position(pose).z < parapet);
    pose.exposed = true;
    CHECK(eye_position(pose).z > parapet);
    CHECK(muzzle_position(pose).z > parapet);
}
