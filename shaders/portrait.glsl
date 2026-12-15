// Face-local features follow the head through skinning. Coordinates in millimetres
// from the centre of the eyes. The finishing pass assigns the profile byte.
vec2 eye_plane() {
    float height = profile == 2u ? 1694.7 : profile == 3u ? 1688.0 : 1692.4;
    return vec2(abs(local.x) * 1000, local.y * 1000 - height);
}

vec3 cornea(float pixel) {
    vec2 d = eye_plane() - vec2(profile == 4u ? 30.3 : 30.0, -1.0);
    float radius = length(d);
    float aa = max(.16, pixel * 550);
    float angle = atan(d.y, d.x + .00001);
    vec3 iris = profile == 2u ? vec3(.044,.063,.056) : profile == 3u ? vec3(.04,.061,.071) :
                profile == 4u ? vec3(.145,.076,.026) : vec3(.069,.029,.012);
    iris *= exp2(1.55 * pc.suit.finishing.x);
    float strands = sin(47 * angle + sin(9 * angle) + radius) + .6*sin(87 * angle - radius);
    iris *= 1 + .21 * strands * (1-smoothstep(.15,.55,aa));
    iris *= 1 - .78*smoothstep(4.5, 5.85, radius);
    iris = mix(vec3(.002), iris, smoothstep(2.65-aa, 2.65+aa, radius));
    vec3 white = vec3(.36,.34,.32) * (1 - .5*smoothstep(6.,14.,radius));
    if (pc.suit.mode >= 2) {
        float rings = sin(15*radius+sin(28*angle)+sin(59*angle));
        iris *= 1+.17*rings*(1-smoothstep(.15,.43,aa));
        iris *= 1-.34*smoothstep(4.,5.6,radius);
        white *= vec3(.79,.73,.68)*(1-.32*smoothstep(5.,11.,radius));
    }
    return mix(iris, white, smoothstep(5.85-aa,5.85+aa,radius)) *
           (1 - .66*smoothstep(-1.,4.7,d.y));
}

float spot(vec2 d, vec2 size) {
    vec2 q = d / size;
    return exp(-dot(q,q));
}

void portrait(inout vec3 skin, inout float roughness, float pixel, float grain) {
    vec2 p = eye_plane();
    float side = sign(local.x);
    float nose = spot(p - vec2(0,-29), vec2(16,26));
    float cheek = spot(p - vec2(42,-30), vec2(22,17));
    float socket = spot(p - vec2(31,1), vec2(19,10));
    float lip = spot(p - vec2(0,profile == 3u ? -59 : -63),vec2(23,8));
    skin *= 1 + vec3(.07,-.046,-.032)*(cheek + nose + .5*lip);
    skin *= 1 - .20*socket;
    // Keep fine beard roots anchored to the jaw, even between individual strands.
    if (profile == 3u) {
        float jawline = smoothstep(68.,88.,-p.y+.6*p.x);
        float upperLip = spot(p-vec2(8,-48),vec2(17,7));
        float stubble = max(jawline,upperLip)*(1-smoothstep(56.,70.,p.x));
        skin *= 1 - stubble * (.39 + .27*grain);
    }
    roughness -= .095*nose + .053*lip + .035*cheek;
    // Brow ridge and tapered hairs. A slight lift on one side breaks symmetry.
    float u = clamp((p.x-11)/44,0,1);
    float arc = (profile == 3u ? 10 : 13) + (profile == 4u ? 3 : 5)*sin(3.14*u*u*.9 + .32)
              - 4*u*u + side*(profile == 2u ? 1.65 : .8);
    float width = (profile == 3u ? 5.1 : 3.9)*(1-.67*u*u);
    width *= 1 + .44*pc.suit.finishing.y;
    float dy = p.y-arc;
    float hair = sin(p.x*3.2 - dy*(1.3+u*5) + 1.5*sin(5*p.x) + 5*grain);
    if (pc.suit.mode >= 2) {
        float strand = p.x - dy*(.28+u*1.7);
        hair = .55*sin(11*strand+3*grain)+.45*sin(18*strand+2*sin(.8*p.x)+.33*dy);
    }
    float aa = clamp(pixel*1000,.4,3);
    float brow = (1-smoothstep(width*.18,width+aa,abs(dy+.43*hair))) *
                 smoothstep(9.,16.,p.x)*(1-smoothstep(48.,57.,p.x));
    skin *= 1 - brow * ((profile == 2u ? .58 : .84) + .10*hair*(1-smoothstep(.4,1.3,aa)));
    roughness += .17*brow;
    // Pigment and fine lines attenuate with projected pixel size.
    float detail = 1-smoothstep(.0008,.0028,pixel);
    float marks = smoothstep(.64,.83,grain) * (cheek + nose);
    float freckles = pc.suit.finishing.w;
    skin *= 1 - detail * clamp((profile == 4u ? .32 : .11) + .43*freckles,0,.68) * marks;
    float crease = abs(p.y+10.5 - .018*(p.x-31)*(p.x-31) + side*.8);
    float fold = (1-smoothstep(.24,1.1+aa,crease)) * spot(p-vec2(32,-10),vec2(14,6));
    if (profile == 2u || profile == 3u) {
        float line = abs(fract((p.y+.002*p.x*p.x+.6*sin(.25*p.x))/6.)-.5)*6.;
        fold += (1-smoothstep(.2,1.2+aa,line))*spot(p-vec2(0,33),vec2(39,9));
    }
    skin *= 1 - detail * fold * (profile == 2u ? .28 : .13);
}
