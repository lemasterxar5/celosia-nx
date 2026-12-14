#version 460
// v194 (the user's request): SMAA 1x, the reference implementation (Jimenez, Echevarria, Sousa, Gutierrez; MIT,
// smaa/LICENSE.txt), its three passes over the resolved scene. build-hybrid-game.ps1 makes three shaders from this
// file: "#define SMAA_PASS n" after #version, and smaa/SMAA.hlsl put in place of the marker line below.
//   0 luma edge detection: image the scene -> the edges (discards where there is none; the target cleared to 0)
//   1 blending weights: image the edges, second the area texture, third the search texture -> the weights
//   2 neighbourhood blending: image the scene, second the weights -> the anti-aliased picture
// u.params = (1 / width, 1 / height, width, height) of the scene; texture rows from the top (D3D's convention,
// as SMAA expects), gl_FragCoord.xy the pixel's centre.
layout(std140,binding=0) uniform Material {
    mat4 clip, directions, colours;
    vec4 params, fog, fogColour, lod, alpha, debug, bgFog;
} u;
#define SMAA_GLSL_4 1
#define SMAA_PRESET_HIGH 1
#define SMAA_RT_METRICS u.params
//@SMAA_HLSL@
layout(binding=0) uniform sampler2D image;
layout(binding=1) uniform sampler2D second;
layout(binding=2) uniform sampler2D third;
layout(location=0) out vec4 outputColour;
void main() {
    vec2 tc=gl_FragCoord.xy*SMAA_RT_METRICS.xy;
#if SMAA_PASS==0
    vec4 off[3];
    SMAAEdgeDetectionVS(tc,off);
    outputColour=vec4(SMAALumaEdgeDetectionPS(tc,off,image),0.0,0.0);
#elif SMAA_PASS==1
    vec2 pix;
    vec4 off[3];
    SMAABlendingWeightCalculationVS(tc,pix,off);
    outputColour=SMAABlendingWeightCalculationPS(tc,pix,off,image,second,third,vec4(0.0));
#else
    vec4 off;
    SMAANeighborhoodBlendingVS(tc,off);
    outputColour=SMAANeighborhoodBlendingPS(tc,off,image,second);
#endif
}
