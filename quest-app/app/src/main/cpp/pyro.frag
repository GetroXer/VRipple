#version 450
// YCbCr (BT.709, rango completo, 4:2:0) -> RGB. Los dos ojos van lado a lado: el color de uno no se mezcla con el del otro
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
layout(set = 0, binding = 0) uniform sampler2D planes[3];
// El color viene a la mitad de resolución. En vez de estirarlo parejo (bordes de color borrosos), de los 4 colores vecinos
// pesan más los que tienen un brillo parecido al de este píxel, que sí viene completo
const float SIMILAR = 40.0;
void main() {
    vec2 size = vec2(textureSize(planes[1], 0));
    float half_texel = 0.5 / size.x, eye = uv.x < 0.5 ? 0.0 : 0.5;
    vec2 c = vec2(clamp(uv.x, eye + half_texel, eye + 0.5 - half_texel), uv.y);
    float y = texture(planes[0], uv).r;
    vec2 p = c * size - 0.5, base = floor(p), f = p - base;
    vec2 a = (base + 0.5) / size, b = (base + 1.5) / size, g = (base + 1.0) / size;
    // (en el orden de textureGather; en el centro de cada color, el filtro da el brillo promedio de sus 4 píxeles)
    vec4 luma = vec4(texture(planes[0], vec2(a.x, b.y)).r, texture(planes[0], b).r, texture(planes[0], vec2(b.x, a.y)).r, texture(planes[0], a).r);
    vec4 d = (luma - y) * SIMILAR;
    vec4 w = vec4((1.0 - f.x) * f.y, f.x * f.y, f.x * (1.0 - f.y), (1.0 - f.x) * (1.0 - f.y)) / (1.0 + d * d);
    w /= w.x + w.y + w.z + w.w;
    float cb = dot(textureGather(planes[1], g), w) - 128.0 / 255.0, cr = dot(textureGather(planes[2], g), w) - 128.0 / 255.0;
    color = vec4(y + 1.5748 * cr, y - 0.187324 * cb - 0.468124 * cr, y + 1.8556 * cb, 1.0);
}
