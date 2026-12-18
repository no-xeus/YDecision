#pragma once
#include "craft/json.h"
#include "geology.h"
#include "travel.h"
#include <algorithm>
#include <stdexcept>

namespace survey {
struct Settings {
    unsigned uploads=64;
    double pixels=.85;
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
    if (!doc->is(Value::Object) || doc->members.size()!=5 ||
        property(*doc,"format",Value::String).s!="yd-relief/1") fail("expected yd-relief/1");
    Settings settings{unsigned(number(*doc,"uploads",8,64,true)),number(*doc,"pixels",.5,2)};
    auto density=float(number(*doc,"density",0,2));
    auto field=std::make_shared<Geology>();
    field->density=density;
    double expansion=0;
    auto& stamps=property(*doc,"stamps",Value::Array).items;
    if (stamps.size()>64) fail("stamp capacity");
    for (auto& v:stamps) {
        if (!v.is(Value::Object) || v.members.size()!=7) fail("expected seven stamp fields");
        auto& name=property(v,"profile",Value::String).s;
        constexpr std::string_view names[]={"sculpt","glacial","gorge","dune","shelf","drift","soil","cut"};
        auto index=std::find(std::begin(names),std::end(names),name);
        if (index==std::end(names)) fail("unknown profile "+name);
        auto slot=size_t(number(v,"spot",8,13,true));
        auto& c=places.at(slot).cam;
        auto up=glm::normalize(c.pos-body.pos);
        auto direction=glm::angleAxis(number(v,"turn",-360,360)*glm::radians(1.),up)*c.forward();
        auto radius=number(v,"radius",1,10000);
        auto height=number(v,"height",-std::min(500.,radius),std::min(500.,radius));
        expansion+=2*std::abs(height);
        if (expansion>1500) fail("cumulative height envelope");
        field->add(body,{up,direction,radius,height,Geology::Profile(index-names),
                   uint32_t(number(v,"seed",0,4294967295.,true)),unsigned(number(v,"erosion",0,128,true))});
    }
    body.geology=field;
    body.high+=expansion;
    body.low-=expansion;
    return settings;
}
}
