#version 330
// Orthographic world view. Map, stipple, and graticule all rotate together.
in vec2 fragTexCoord;
out vec4 finalColor;
uniform sampler2D texture0;
uniform float phase;

void main() {
    vec2 p = (fragTexCoord - .5) * vec2(2.5, -2.5);
    float r = length(p);
    float z = sqrt(max(.0,1. - dot(p,p)));
    vec2 q = mat2(.966,.259,-.259,.966) * p;
    vec3 n = vec3(q.x,.949*q.y+.315*z,.949*z-.315*q.y);
    vec2 uv = vec2(atan(n.x,n.z)/6.2831853+.5+phase, .5-asin(clamp(n.y,-1.,1.))/3.14159265);
    vec2 map = uv * vec2(168.,84.);
    map.x += mod(floor(map.y),2.)*.5;
    vec2 cell = floor(map)+.5;
    cell.x -= mod(floor(map.y),2.)*.5;
    float land = texture(texture0, fract(cell/vec2(168.,84.))).r;
    float dotLight = 1.-smoothstep(.16,.39,length(fract(map)-.5));
    vec2 lines = abs(fract(uv * vec2(24.,12.)+.5)-.5);
    float grid = exp2(-min(lines.x,lines.y)*65.);
    float rim = abs(r-1.);
    vec3 tint = vec3(.06,.68,1.);
    vec3 c = tint * (.16*exp2(-rim*18.) + .52*exp2(-rim*160.));
    float key = .68 + .32*clamp(-p.x+p.y,0.,1.);
    if (r<1.) {
        c += tint * (.058 + .27*grid + .2*pow(r,4.));
        c += vec3(.39,.97,1.) * dotLight * (.095+land*.97) * key;
        c += vec3(.02,.16,.19)*land;
        c += tint * .14*exp2(-abs(n.y)*100.);
    }
    c += vec3(.46,.92,1.)*exp2(-rim*280.)*key;
    finalColor=vec4(c,1.);
}
