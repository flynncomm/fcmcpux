#version 330
// A fixed panorama behind the text. The origin is on the floor, below the skyline.
// Render only when the directory data changes. One unit = panorama height.
in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;
uniform int lotCount;
const float gate=.5;
uniform int streets[32]; // address to building index, -1 for vacant land
uniform vec4 towers[32]; // center, half-width, measured height, signed facade seed

float hash1(float id) {
    float n = fract(id * .1031);
    n *= n + 33.33;
    return fract(n * (n + n));
}

float pulse(float distance, float width) {
    return exp2(-abs(distance) / width);
}

const vec3 ice = vec3(.23, .92, 1.2);
const vec3 blue = vec3(.018, .54, 1.);
const vec3 gold = vec3(1., .48, .14);

// Keep in sync with roofline() in grid.c. All four designs reach y=1.
float roofline(float x, int style) {
    float u=abs(x);
    if (u>.86) return .105;
    if (style==0 && x<-.40) return .84-1.26*(u-.4);
    if (style==1 && u>.40) return .18+.33*(.86-u);
    if (style==2 && u>.40) return .51+.20*step(.60,u)-.35*(u-.40);
    if (u>.61) return (x>0. ? .29 : .42)-.24*(u-.61);
    if (u>.40) return (x>0. ? .67 : .56)-.42*(u-.40);
    if (style==0) return 1.-.36*max(0.,x+.16);
    if (style==1) return 1.-.48*max(0.,u-.15);
    if (style==2) return u<.10 ? .56 : x<0. ? .89 : 1.;
    return 1.-(x>.12 ? .22 : 0.)-(x<-.25 ? .1 : 0.);
}

vec3 tower(vec3 sky, vec4 lot, float u, float y) {
    float x = (u-lot.x) / lot.y;
    if (abs(x)>1. || y>lot.z) return sky;
    float id = abs(lot.w);
    float seed = hash1(id);
    x *= lot.x<gate ? 1. : -1.;
    float w = 3.6*lot.y;
    int style=int(id)%4;
    float top=lot.z*roofline(x,style)-y;
    if (top<0.) return sky;
    float v=y/lot.z, a=abs(x);
    float edge=min(min(abs(a-.4),abs(a-.61)),min(abs(a-.86),1.-a))*w;
    vec3 lamp=lot.w<0. ? gold : mix(ice,blue,.48*seed);
    float facet=fract((x+.12)*1.91);
    vec3 c=vec3(.002,.009,.024)+blue*(.012+.113*pow(facet,4.));
    // Tilted glazing, dark service floors and a narrow reflection on each face.
    c+=ice*(.052*pulse(x-v*.46+.23,.084)+.022*pulse(x-v*.46+.34,.02));
    float storey=y*(59.+18.*seed)+seed;
    float col=x*w*82.;
    float windows=step(.55,hash1(floor(col)+37.*floor(storey)+id))*step(.32,fract(col));
    c+=ice*.19*windows*step(.59,fract(storey));
    c+=blue*.074*pulse(fract(storey)-.83,.085);
    float rail=(x+.16-.24*clamp((v-.18)*7.,0.,1.))*w;
    if (style==0) rail=(x+.24)*w;
    if (style==1) rail=(a-.19)*w;
    if (style==2) rail=(a-.11)*w;
    if (style==3) c+=lamp*.27*pulse(fract(v*6.)-.5,.037)*step(a,.4);
    // Different roof cuts, service bands and maintenance lights per structure.
    vec3 accent=style==2 ? gold : lamp;
    c+=accent*(.95*pulse(rail,.0034)+.12*pulse(rail,.012));
    c+=blue*.46*pulse(rail+.009,.0016);
    c+=lamp*(1.12*pulse(top,.0045)+.37*pulse(top-.014,.0016));
    c+=gold*.75*pulse(v-.69,.023)*step(a,.4)*step(.27,fract(x*6.+seed));
    c+=ice*.22*pulse(top-.021,.0016)*step(.4,seed);
    c+=blue*(.68*pulse(edge,.0021)+.07*pulse(edge,.012));
    c+=lamp*.38*pulse(edge-.009,.0014)*step(.24,fract(y*12.+seed));
    c+=gold*.84*pulse(top-.006,.0024)*step(.69,fract(x*3.+seed));
    c+=gold*.42*pulse(rail-.01,.0019)*step(.88,fract(v*4.+seed));
    c+=lamp*.51*pulse(y-.018,.002);
    return c;
}

void main() {
    float u = fragTexCoord.x;
    vec2 p = vec2((u - gate) * 3.6, .64 - fragTexCoord.y);
    float x = p.x, y = p.y;
    float d = length(p);
    vec3 c = blue * (.10 * pulse(y,.14) + .11 * pulse(d,.32));
    c += vec3(.015,.09,.17)*pulse(y,.32)*pulse(x,.86);
    // Distant vaulted light, behind the buildings.
    float a = atan(p.y,p.x);
    float ring = pulse(d-.352,.0016) + .23*pulse(d-.352,.018);
    c += blue * (ring*.63 + .31*pulse(d-.335,.0011)) * smoothstep(.0,.15,y);
    c += ice * pulse(d-.37,.0023) * step(.72, fract(a*32.)) * .42;
    c += ice * .49*pulse(d-.305,.0015)*step(.56,fract(a*2.6));
    c += blue * .27 * pulse(d-.427,.0015) * step(.21,fract(a*3.));
    c += gold * .77 * pulse(d-.352,.0021) * step(.974,fract(a*2.8));
    // Split vanes radiate from the center of the vault. The floor picks up
    // narrower, broken reflections between the converging guide tracks.
    float theta=atan(abs(x),abs(y)+.00001);
    float vane=fract(7.*theta);
    float span=smoothstep(.14,.32,d)*(1.-smoothstep(.34,.51,d));
    c+=span*ice*.32*pulse(vane-.27,.023);
    c+=span*blue*.061*step(.26,vane)*step(vane,.77);
    c+=gold*.87*pulse(d-.244,.0031)*step(.22,fract(theta*2.25));
    c+=ice*.55*pulse(d-.237,.0025)*step(.58,fract(theta*9.));
    c+=ice*.38*pulse(d-.414,.0026)*step(.3,fract(theta*3.2));
    c+=ice*.31*pulse(d-.452,.019)*step(.89,fract(theta*15.));
    c+=gold*.63*pulse(abs(x)-.013,.002)*pulse(y-.165,.09);
    c += ice * .26*pulse(x,.002) * (1.-smoothstep(.42,.43,y));
    c += .093 * blue * pulse(x,.031);
    vec2 dust = p * vec2(68.,45.);
    float star = hash1(dot(floor(dust),vec2(127.7,83.9)));
    c += ice * step(.978,star) * pulse(length(fract(dust)-.5),.095) * .46;
    if (lotCount>0) {
        // Constant-time lookup, including the mirrored image on the floor.
        float lane = (u-.1*step(gate,u))/.9;
        int i=streets[clamp(int(lane*32.),0,31)];
        if (i>=0 && i<lotCount) {
            vec4 lot = towers[i];
            if (y>0.) c=tower(c,lot,u,y);
            else {
                float ripple=hash1(floor(y*380.));
                c+=tower(vec3(0.),lot,u+(ripple-.5)*.002,-y*1.25)
                   *(.50+.49*ripple)*pulse(y,.102);
            }
        }
    }
    if (y > 0.) {
        c += blue*.105*pulse(y,.031);
        // Elevated transit guides on both sides of the central aperture.
        float deck=.041+.018*clamp(abs(x)-.42,0.,1.);
        float outside=smoothstep(.35,.55,abs(x));
        c+=outside*(ice*.21*pulse(y-deck,.0013)+blue*.30*pulse(y-deck+.008,.0017));
        c+=outside*gold*.83*pulse(y-deck+.004,.0035)*step(.90,fract(x*3.1));
    } else {
        float f = max(-y,.001);
        float u = x/f, v = .48/f;
        float dx = abs(fract(u*.44+.5)-.5)*f;
        float dy = abs(fract(v+.5)-.5)*f*f;
        float fade = smoothstep(.006,.13,f);
        c += blue * (.09*pulse(x,.32)+ .15*pulse(x,.012));
        c += fade * (ice*.42*pulse(dx,.0009) + blue*.34*pulse(dx,.006));
        c += fade * (ice*.34*pulse(dy,.00054) + blue*.22*pulse(dy,.003));
        c += blue * pulse(f,.032) * (.11+.37*pow(abs(sin(x*62.)),9.));
        // A pair of reflected light paths converging on the gate.
        float rail = abs(x)-f*1.42;
        vec3 track = x<0. ? ice : gold;
        c += track * (1.2*pulse(rail,.003)+.2*pulse(rail,.016)+.69*pulse(rail-f*.21,.0015));
        c += track * .35*pulse(rail+f*.2,.001)*step(.42,fract(v*2.1));
        c += ice*.65*pulse(rail+f*.32,.002)*step(.52,fract(v*1.4));
        c += blue * .08 * pulse(rail,.11);
        float lane=abs(x)-f*3.8;
        c+=fade*(ice*.68*pulse(lane,.004)+blue*.24*pulse(lane-.04,.014));
        c+=fade*gold*.62*pulse(lane+.041,.008)*step(.7,fract(v*1.8));
    }
    c += blue*.19*pulse(y,.012) + ice*.67*pulse(y,.0021);
    c += ice * (.68*pulse(d,.021)+.16*pulse(y,.008)*pulse(x,.6));
    c *= 1.-smoothstep(.35,.64,y);
    c *= .76+.24*pulse(x,1.08);
    // Keep dim windows and grid lines; roll off the brightest reflections
    // so even a stroke across the vanishing point has a dark background.
    c *= 1.37 * inversesqrt(1. + 29. * dot(c*c, vec3(.2126,.7152,.0722)));
    // Include the terminal ground once, when building the panorama.
    finalColor = vec4(fragColor.rgb + c,1.);
}
