#include "MsdfProgram.h"

#include "GL.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

namespace uipreview {

namespace {

const char* const shader_vert = R"(#version 330
uniform vec2 _translate;
uniform mat4 _transform;
uniform vec2 _colourMode;

in vec2 inPosition;
in vec4 inColor0;
in vec2 inTexCoord0;

out vec2 fragTexCoord;
out vec4 fragColor;

vec3 SrgbToLinear(vec3 c) {
	return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

void main() {
	fragTexCoord = inTexCoord0;
	fragColor = inColor0;

	// Slate is handed text colour straight and decodes it, and the material premultiplies in linear.
	// Decoding the premultiplied colour instead darkens every partly covered pixel.
	if (_colourMode.x > 0.5 && inColor0.a > 0.0)
		fragColor.rgb = SrgbToLinear(clamp(inColor0.rgb / inColor0.a, 0.0, 1.0)) * inColor0.a;

	gl_Position = _transform * vec4(inPosition + _translate, 0.0, 1.0);
}
)";

// FOLIO_MSDF_GLSL_BEGIN
// Translation of Shaders/Private/FolioMsdf.ush. Keep the two in step; the parity script diffs
// them after a fixed token mapping, which catches drift in the maths before any screenshot is taken.
const char* const shader_frag = R"(#version 330
uniform sampler2D _atlas;
uniform vec2 _unitRange;
uniform float _threshold;
uniform float _mode;
uniform float _offset;
uniform float _softness;
uniform float _sharpen;
uniform sampler2D _fill;
uniform vec2 _fillUvScale;
uniform float _fillStrength;
uniform float _viewportHeight;
uniform vec2 _colourMode;

in vec2 fragTexCoord;
in vec4 fragColor;

out vec4 finalColor;

// FOLIO_MSDF_HOST_BEGIN
// The colour pipeline is the host's: Slate encodes the material's output for the backbuffer.
vec3 LinearToSrgb(vec3 c) {
	c = max(c, vec3(0.0));
	return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}
// FOLIO_MSDF_HOST_END

float FolioMsdfMedian(vec3 Field) {
	return max(min(Field.r, Field.g), min(max(Field.r, Field.g), Field.b));
}

void main() {
	vec4 Sample = texture(_atlas, fragTexCoord);
	float MedianDistance = FolioMsdfMedian(Sample.rgb);
	float TrueDistance = Sample.a;

	float Spread = max(0.5 * dot(_unitRange, 1.0 / fwidth(fragTexCoord)) * _sharpen, 1.0);

	// FOLIO_MSDF_HOST_BEGIN
	// Where the fill pattern is read from is the host's job, not the field maths: Unreal's
	// material computes it from SvPosition in the Custom node, and this does the same from
	// gl_FragCoord. GL puts the origin at the bottom and every other renderer puts it at the top,
	// so it is flipped here and a pattern lands the same way round in both. The parity script
	// skips this block for exactly that reason.
	vec2 FillUV = vec2(gl_FragCoord.x, _viewportHeight - gl_FragCoord.y) * _fillUvScale;
	// FOLIO_MSDF_HOST_END

	float Coverage;
	if (_mode < 0.5) {
		Coverage = clamp((MedianDistance - _threshold) * Spread + 0.5, 0.0, 1.0);
	} else if (_mode < 1.5) {
		Coverage = clamp((TrueDistance - (_threshold - _offset)) * Spread + 0.5, 0.0, 1.0);
	} else if (_mode < 2.5) {
		// The lower bound is clamped to zero because the field saturates there. Left negative, a
		// pixel far outside the glyph still reads somewhere up the ramp, and every glyph quad
		// picks up a uniform wash out to its corners - a second, blocky glow sitting behind the
		// real one, with hard edges where the quads meet.
		float Lower = max(_threshold - _offset - _softness, 0.0);

		// smoothstep is a division by the width of its ramp, so a glow asked for with no blur at
		// all would divide by zero. A ramp narrower than this is already a hard edge on screen.
		float Upper = max(_threshold - _offset + _softness, Lower + 0.0001);
		Coverage = smoothstep(Lower, Upper, TrueDistance);
	} else {
		// A hinted glyph bitmap rather than a field: the page holds coverage, nothing to resolve.
		Coverage = Sample.r;

		// Coverage is linear, and a target storing encoded colour blends in encoded space, which
		// thickens dark text on light and thins light text on dark. Blending in linear light works
		// out to 1 - (1 - c)^(1/g) for dark text and c^(1/g) for light; the text colour's luminance
		// chooses between them. g is 1.45 rather than the display's 2.2: the full correction thins
		// dark text until it reads lighter than the same face drawn from fields at the next size up.
		// Mode 4 is for a target that already blends linearly.
		if (_mode < 3.5) {
			float Luminance = clamp(dot(fragColor.rgb, vec3(0.2126, 0.7152, 0.0722)) / max(fragColor.a, 0.0001), 0.0, 1.0);
			float Dark = 1.0 - pow(1.0 - Coverage, 1.0 / 1.45);
			float Light = pow(Coverage, 1.0 / 1.45);
			Coverage = mix(Dark, Light, Luminance);
		}
	}

	vec4 Result = fragColor * Coverage;

	// Filling text with a pattern rather than a flat colour. The sample is premultiplied too, so
	// multiplying carries its alpha through and a transparent part of the pattern cuts a hole in
	// the text. FillUV is computed by the caller, from screen position, so the pattern is
	// continuous across a whole run instead of restarting on every glyph quad.
	if (_fillStrength > 0.0) {
		vec4 Pattern = texture(_fill, FillUV);
		Result *= mix(vec4(1.0, 1.0, 1.0, 1.0), Pattern, _fillStrength);
	}

	finalColor = Result;

	// FOLIO_MSDF_HOST_BEGIN
	if (_colourMode.y > 0.5)
		finalColor.rgb = LinearToSrgb(finalColor.rgb);
	// FOLIO_MSDF_HOST_END
}
)";
// FOLIO_MSDF_GLSL_END

bool CompileStage(GLenum type, const char* source, GLuint& out_shader, std::string& error)
{
	out_shader = glCreateShader(type);
#ifdef __EMSCRIPTEN__
	// The same source under an ES header, which has to replace the desktop #version line.
	const char* const sources[] = {"#version 300 es\nprecision highp float;\n", std::strchr(source, '\n') + 1};
	glShaderSource(out_shader, 2, sources, nullptr);
#else
	glShaderSource(out_shader, 1, &source, nullptr);
#endif
	glCompileShader(out_shader);

	GLint status = GL_FALSE;
	glGetShaderiv(out_shader, GL_COMPILE_STATUS, &status);
	if (status == GL_TRUE)
		return true;

	GLint length = 0;
	glGetShaderiv(out_shader, GL_INFO_LOG_LENGTH, &length);
	std::vector<char> log((size_t)std::max(length, 1));
	glGetShaderInfoLog(out_shader, length, nullptr, log.data());
	error = log.data();

	glDeleteShader(out_shader);
	out_shader = 0;
	return false;
}

} // namespace

MsdfProgram::~MsdfProgram()
{
	if (program != 0)
		glDeleteProgram(program);
}

bool MsdfProgram::Initialise(std::string& error)
{
	GLuint vertex = 0, fragment = 0;
	if (!CompileStage(GL_VERTEX_SHADER, shader_vert, vertex, error))
		return false;
	if (!CompileStage(GL_FRAGMENT_SHADER, shader_frag, fragment, error))
	{
		glDeleteShader(vertex);
		return false;
	}

	program = glCreateProgram();
	glAttachShader(program, vertex);
	glAttachShader(program, fragment);

	// Same indices the base backend binds, so its vertex layout describes our buffers too.
	glBindAttribLocation(program, 0, "inPosition");
	glBindAttribLocation(program, 1, "inColor0");
	glBindAttribLocation(program, 2, "inTexCoord0");

	glLinkProgram(program);
	glDeleteShader(vertex);
	glDeleteShader(fragment);

	GLint status = GL_FALSE;
	glGetProgramiv(program, GL_LINK_STATUS, &status);
	if (status != GL_TRUE)
	{
		GLint length = 0;
		glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
		std::vector<char> log((size_t)std::max(length, 1));
		glGetProgramInfoLog(program, length, nullptr, log.data());
		error = log.data();

		glDeleteProgram(program);
		program = 0;
		return false;
	}

	uniform_translate = glGetUniformLocation(program, "_translate");
	uniform_transform = glGetUniformLocation(program, "_transform");
	uniform_atlas = glGetUniformLocation(program, "_atlas");
	uniform_unit_range = glGetUniformLocation(program, "_unitRange");
	uniform_threshold = glGetUniformLocation(program, "_threshold");
	uniform_mode = glGetUniformLocation(program, "_mode");
	uniform_offset = glGetUniformLocation(program, "_offset");
	uniform_softness = glGetUniformLocation(program, "_softness");
	uniform_sharpen = glGetUniformLocation(program, "_sharpen");
	uniform_fill = glGetUniformLocation(program, "_fill");
	uniform_fill_uv_scale = glGetUniformLocation(program, "_fillUvScale");
	uniform_fill_strength = glGetUniformLocation(program, "_fillStrength");
	uniform_viewport_height = glGetUniformLocation(program, "_viewportHeight");
	uniform_colour_mode = glGetUniformLocation(program, "_colourMode");

	return true;
}

void MsdfProgram::Bind(const Rml::Matrix4f& transform, Rml::Vector2f translation, unsigned int texture,
	const Folio::FMsdfShaderParams& params, const Folio::FMsdfEffectParams& effect, float sharpen,
	unsigned int fill, float viewport_height, bool decode, bool encode)
{
	glUseProgram(program);

	glUniform2f(uniform_colour_mode, decode ? 1.0f : 0.0f, encode ? 1.0f : 0.0f);

	glUniformMatrix4fv(uniform_transform, 1, GL_FALSE, transform.data());
	glUniform2fv(uniform_translate, 1, &translation.x);
	glUniform2f(uniform_unit_range, params.UnitRangeX, params.UnitRangeY);
	glUniform1f(uniform_threshold, params.Threshold);
	glUniform1f(uniform_mode, params.Mode);
	glUniform1f(uniform_offset, params.OffsetEm);
	glUniform1f(uniform_softness, params.SoftnessEm);
	glUniform1f(uniform_sharpen, sharpen);

	const bool has_fill = fill != 0 && effect.FillSizePx > 0.0f;
	const float scale = has_fill ? 1.0f / effect.FillSizePx : 0.0f;
	glUniform2f(uniform_fill_uv_scale, scale, scale);
	glUniform1f(uniform_fill_strength, has_fill ? 1.0f : 0.0f);
	glUniform1f(uniform_viewport_height, viewport_height);

	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, texture);
	glUniform1i(uniform_atlas, 0);

	// Bound even when unused: a sampler left pointing at a unit with no texture is undefined, and
	// on some drivers that is a black draw rather than the ignored branch it looks like.
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, has_fill ? fill : texture);
	glUniform1i(uniform_fill, 1);
	glActiveTexture(GL_TEXTURE0);
}

void MsdfGeometry::Upload(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices)
{
	if (vao == 0)
	{
		glGenVertexArrays(1, &vao);
		glGenBuffers(1, &vbo);
		glGenBuffers(1, &ibo);
	}

	glBindVertexArray(vao);

	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(vertices.size() * sizeof(Rml::Vertex)), vertices.data(), GL_STATIC_DRAW);

	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Rml::Vertex), (const GLvoid*)offsetof(Rml::Vertex, position));
	glEnableVertexAttribArray(1);
	glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Rml::Vertex), (const GLvoid*)offsetof(Rml::Vertex, colour));
	glEnableVertexAttribArray(2);
	glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Rml::Vertex), (const GLvoid*)offsetof(Rml::Vertex, tex_coord));

	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(indices.size() * sizeof(int)), indices.data(), GL_STATIC_DRAW);

	glBindVertexArray(0);
	index_count = int(indices.size());
}

void MsdfGeometry::Release()
{
	if (vao != 0)
	{
		glDeleteVertexArrays(1, &vao);
		glDeleteBuffers(1, &vbo);
		glDeleteBuffers(1, &ibo);
		vao = vbo = ibo = 0;
		index_count = 0;
	}
}

} // namespace uipreview
