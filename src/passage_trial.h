#pragma once
#include "geology.h"
#include "travel.h"

// An excavation under the original grade, closed above by the static vault.
// The render fixture and the character traversal test use this exact frame.
struct PassageTrial {
    glm::dvec3 centre, forward, up;
    glm::dquat rot;

    static PassageTrial excavate(Body& b,const Camera& anchor) {
        auto up=glm::normalize(anchor.pos-b.pos);
        auto forward=glm::normalize(anchor.forward()-up*glm::dot(anchor.forward(),up));
        auto field=std::make_shared<Geology>();
        field->add(b,{up,forward,44,-5.7,Geology::Profile::Cut,3});
        field->clearings.push_back(Clearing::vault(up*(b.radius+b.height(up)-5.7),glm::quatLookAt(forward,up),false,false));
        b.geology=field;
        b.low-=6;
        return {b.pos+up*(b.radius+b.height(up)),forward,up,glm::quatLookAt(forward,up)};
    }

    Camera eye(const Body& b,double metres) const {
        auto p=centre+forward*metres;
        return camera_at(b,glm::normalize(p-b.pos),Sim::EYES,forward,.08);
    }
};
