#version 450
layout(location = 0) in vec3 position;
layout(location = 1) in vec2 texel;
layout(location = 2) in vec4 color;
layout(location = 3) in vec3 normal;
layout(std140, set = 1, binding = 0) uniform WorldCameraUniform {
    vec4 eye_and_focal_x;
    vec4 right_and_focal_y;
    vec4 up_and_near;
    vec4 forward_and_far;
    vec4 uv_scale;
    mat4 model;
} u_cam;
layout(location = 0) noperspective out vec2 uv;
layout(location = 1) noperspective out vec4 tint;
layout(location = 2) out vec3 v_normal;
layout(location = 3) out vec4 v_world_pos;
void main() {
    vec3 world_pos = (u_cam.model * vec4(position, 1.0)).xyz;
    vec3 d = world_pos - u_cam.eye_and_focal_x.xyz;
    float cx = dot(d, u_cam.right_and_focal_y.xyz);
    float cy = dot(d, u_cam.up_and_near.xyz);
    float cz = dot(d, u_cam.forward_and_far.xyz);
    float near_p = u_cam.up_and_near.w;
    float far_p = u_cam.forward_and_far.w;
    float clip_z = ((cz - near_p) * far_p) / (far_p - near_p);
    gl_Position = vec4(cx * u_cam.eye_and_focal_x.w, cy * u_cam.right_and_focal_y.w, clip_z, cz);
    uv = texel * u_cam.uv_scale.xy;
    tint = color;
    vec3 wn = mat3(u_cam.model) * normal;
    v_normal = length(wn) > 0.001 ? normalize(wn) : vec3(0.0, 1.0, 0.0);
    v_world_pos = vec4(world_pos, 1.0);
}
