#pragma once
#include "craft/json.h"
#include "geology.h"
#include "travel.h"
#include "weather.h"
#include <algorithm>
#include <stdexcept>
#include <optional>

namespace survey {
struct Frame {
    glm::dvec3 up, forward;

    Frame at(double radius, glm::dvec2 offset, double turn=0) const {
        auto right=glm::cross(forward,up);
        auto normal=glm::normalize(up*radius+right*offset.x+forward*offset.y);
        auto tangent=glm::normalize(forward-normal*glm::dot(forward,normal));
        return {normal,glm::angleAxis(glm::radians(turn),normal)*tangent};
    }
};
struct Formation {
    std::string mesh;
    Frame frame;
    glm::dvec3 position(const Body& b) const { return b.pos+frame.up*(b.radius+b.height(frame.up)); }
    glm::dquat rotation() const { return glm::quatLookAt(frame.forward,frame.up); }
};
struct Region {
    Frame anchor, camera;
    std::vector<Formation> formations;
};
struct Settings {
    unsigned uploads=64;
    double pixels=.85;
    std::optional<Region> region;
};

// Strict survey-only import. Publish once before Streamer, Sim and Weather
// take their snapshots. A malformed record must leave the Body unchanged.
inline Settings recipe(Body& body,const std::vector<Place>& places,std::string_view text) {
    using namespace craft::json;
    auto fail=[](std::string message) -> void {
        throw std::invalid_argument(Writer{}.begin_object().field("geometry_error",message).end_object().str());
    };
    Error error;
    auto doc=parse(text,&error);
    if (!doc) fail(error.message+" at line "+std::to_string(error.line));
    auto property=[&](const Value& v,const char* key,Value::Type type) -> const Value& {
        auto x=v.get(key);
        if (!x || !x->is(type)) fail(std::string("invalid ")+key+" at line "+std::to_string(v.line));
        return *x;
    };
    auto number=[&](const Value& v,const char* key,double low,double high,bool integer=false) {
        auto n=property(v,key,Value::Number).n;
        if (!(low<=n && n<=high) || (integer && std::floor(n)!=n)) fail(std::string("range ")+key);
        return n;
    };
    auto vector=[&](const Value& v,const char* key,int n) {
        const auto& a=property(v,key,Value::Array).items;
        if (a.size()!=size_t(n)) fail(std::string("dimension ")+key);
        glm::dvec3 out(0);
        for (int i=0;i<n;++i) {
            if (!a[i].is(Value::Number) || !(std::abs(a[i].n)<=10000)) fail(std::string("range ")+key);
            out[i]=a[i].n;
        }
        return out;
    };
    auto angle=[&](const Value& v){ return number(v,"turn",-360,360); };
    const auto& format=property(*doc,"format",Value::String).s;
    const bool local=format=="yd-relief/2";
    const bool bank=local && doc->get("bank_buffer_m");
    const bool clearings=local && doc->get("clearings");
    if (!doc->is(Value::Object) || (!local && format!="yd-relief/1") ||
        doc->members.size()!=(local ? 8u+clearings+bank : 5u)) fail("expected yd-relief/1 or yd-relief/2");
    Settings settings{unsigned(number(*doc,"uploads",8,64,true)),number(*doc,"pixels",.5,2),{}};
    auto frame=[&](const Value& v) {
        return settings.region->anchor.at(body.radius,glm::dvec2(vector(v,"offset",2)),angle(v));
    };
    if (local) {
        auto& region=settings.region.emplace();
        const auto& anchor=property(*doc,"anchor",Value::Object);
        if (anchor.members.size()!=2) fail("expected anchor up and forward");
        auto up=vector(anchor,"up",3), heading=vector(anchor,"forward",3);
        if (!(glm::length(up)>1e-8 && glm::length(heading)>1e-8)) fail("zero anchor axis");
        up=glm::normalize(up);
        auto right=glm::cross(glm::normalize(heading),up);
        if (!(glm::length(right)>1e-6)) fail("parallel anchor axes");
        region.anchor={up,glm::cross(up,glm::normalize(right))};
        region.camera=region.anchor.at(body.radius,glm::dvec2(vector(*doc,"camera",2)));
        const auto& rocks=property(*doc,"formations",Value::Array).items;
        if (rocks.size()>Clearing::limit) fail("formation capacity");
        for (const auto& rock:rocks) {
            if (!rock.is(Value::Object) || rock.members.size()!=3) fail("expected three formation fields");
            const auto& mesh=property(rock,"mesh",Value::String).s;
            if (mesh!="arch" && mesh!="tunnel" && mesh!="crossing") fail("unknown formation "+mesh);
            region.formations.push_back({mesh,frame(rock)});
        }
    }
    auto density=float(number(*doc,"density",0,2));
    auto field=std::make_shared<Geology>();
    field->density=density;
    if (bank) field->woody_bank=64+unsigned(std::ceil(4*number(*doc,"bank_buffer_m",0,15)));
    double expansion=0;
    auto& stamps=property(*doc,"stamps",Value::Array).items;
    if (stamps.size()>Geology::limit) fail("stamp capacity");
    for (auto& v:stamps) {
        if (!v.is(Value::Object) || v.members.size()!=7) fail("expected seven stamp fields");
        auto& name=property(v,"profile",Value::String).s;
        constexpr std::string_view names[]={"sculpt","glacial","gorge","dune","shelf","drift","soil","cut","strata","watershed"};
        auto index=std::find(std::begin(names),std::end(names),name);
        if (index==std::end(names)) fail("unknown profile "+name);
        Frame location;
        if (local) location=frame(v);
        else {
            auto slot=size_t(number(v,"spot",8,13,true));
            if (slot>=places.size()) fail("survey spot unavailable");
            auto& c=places[slot].cam;
            auto up=glm::normalize(c.pos-body.pos);
            location={up,glm::angleAxis(glm::radians(angle(v)),up)*c.forward()};
        }
        auto radius=number(v,"radius",1,10000);
        auto height=number(v,"height",-std::min(500.,radius),std::min(500.,radius));
        if (name=="watershed" && (height<=0 || number(v,"erosion",0,128,true)==0))
            fail("watershed requires positive depth and steps");
        expansion+=2*std::abs(height);
        if (expansion>1500) fail("cumulative height envelope");
        field->add(body,{location.up,location.forward,radius,height,Geology::Profile(index-names),
                   uint32_t(number(v,"seed",0,4294967295.,true)),unsigned(number(v,"erosion",0,128,true))});
    }
    if (local) {
        auto edited=body;
        edited.geology=field;
        for (auto& rock:settings.region->formations)
            field->clearings.push_back(Clearing::vault(rock.position(edited)-body.pos,rock.rotation(),
                                                       rock.mesh=="arch",rock.mesh=="crossing"));
    }
    if (clearings) {
        const auto& cuts=property(*doc,"clearings",Value::Array).items;
        if (cuts.size()+field->clearings.size()>Clearing::limit) fail("clearing capacity");
        auto edited=body;
        edited.geology=field;
        for (auto& cut:cuts) {
            if (!cut.is(Value::Object) || cut.members.size()!=3) fail("expected three clearing fields");
            auto f=frame(cut);
            glm::dvec2 half(vector(cut,"half",2));
            if (half.x<=0 || half.y<=0 || half.x>40 || half.y>40) fail("clearing half range");
            auto origin=f.up*(body.radius+edited.height(f.up));
            field->clearings.push_back({origin,glm::cross(f.forward,f.up),f.forward,half});
        }
    }
    body.geology=field;
    body.high+=expansion;
    body.low-=expansion;
    return settings;
}

inline std::string describe(const Region& region,const Body& b,const Weather& weather) {
    craft::json::Writer out;
    auto vec=[&](const char* key,glm::dvec3 v) {
        out.key(key).begin_array().value(v.x).value(v.y).value(v.z).end_array();
    };
    out.begin_object().field("format","yd-inspection/1").field("radius_m",b.radius)
        .field("camera_ground_m",b.height(region.camera.up))
        .field("camera_water_depth_m",weather.water(region.camera.up,0).depth)
        .field("camera_offset_m",b.geology->offset(region.camera.up*b.radius));
    if (b.geology->woody_bank) out.field("bank_buffer_m",.25*b.geology->woody_bank-16);
    vec("camera_up",region.camera.up);
    vec("camera_forward",region.camera.forward);
    out.key("stamps").begin_array();
    for (const auto& t:b.geology->layers()) {
        auto [lo,hi]=std::minmax_element(t.grid.begin(),t.grid.end());
        out.begin_object().field("pitch_m",2*t.radius/Geology::N).field("min_m",double(*lo)).field("max_m",double(*hi));
        vec("origin_m",t.origin);
        vec("forward",t.forward);
        out.end_object();
    }
    out.end_array().key("clearings").begin_array();
    for (const auto& cut:b.geology->clearings) {
        out.begin_object().field("half_width_m",cut.half.x).field("half_length_m",cut.half.y);
        vec("origin_m",cut.centre);
        vec("forward",cut.along);
        out.end_object();
    }
    out.end_array().key("formations").begin_array();
    for (const auto& rock:region.formations) {
        out.begin_object().field("mesh",rock.mesh)
            .field("ground_m",b.height(rock.frame.up))
            .field("water_depth_m",weather.water(rock.frame.up,0).depth);
        vec("position_world_m",rock.position(b));
        vec("forward",rock.frame.forward);
        vec("up",rock.frame.up);
        out.end_object();
    }
    return out.end_array().end_object().str();
}
}
