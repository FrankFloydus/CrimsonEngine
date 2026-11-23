/* clang-format off */
#[modes]

mode_default =

#[vertex]

uniform highp vec4 clip_center;
uniform highp vec4 clip_right;
uniform highp vec4 clip_up;

void main() {
	vec2 corner = vec2((gl_VertexID & 1) == 0 ? -1.0 : 1.0, (gl_VertexID & 2) == 0 ? -1.0 : 1.0);
	vec4 clip = clip_center + clip_right * corner.x + clip_up * corner.y;
	gl_Position = vec4(clip.xy, -clip.w, clip.w);
}

#[fragment]

layout(location = 0) out vec4 frag_color;

void main() {
	frag_color = vec4(1.0);
}
