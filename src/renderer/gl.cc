#include <renderer/gl.h>

#include <stdexcept>
#include <vector>

namespace openrayman::gl
{
	static std::string header(api api)
	{
		// highp: mediump is 16-bit on mobile GPUs, too coarse for world positions (steps of half a
		// unit around 500), light ranges squared (past 65504) and the shaders' hash constants.
		// OpenGL ES 3.0 requires highp in both stages.
		if(api == api::gles30)
			return "#version 300 es\nprecision highp float;\nprecision highp int;\n";
		return "#version 330 core\n";
	}

	static GLuint compile(GLenum type, const std::string& source)
	{
		GLuint shader = glCreateShader(type);
		const char* text = source.c_str();
		glShaderSource(shader, 1, &text, nullptr);
		glCompileShader(shader);

		GLint ok = 0;
		glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
		if(!ok)
		{
			GLint length = 0;
			glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
			std::vector<char> log(static_cast<std::size_t>(length) + 1);
			glGetShaderInfoLog(shader, length, nullptr, log.data());
			glDeleteShader(shader);
			throw std::runtime_error(std::string("shader compile failed: ") + log.data());
		}
		return shader;
	}

	GLuint create_program(api api, const std::string& vertex_source, const std::string& fragment_source)
	{
		GLuint vs = compile(GL_VERTEX_SHADER, header(api) + vertex_source);
		GLuint fs;
		try
		{
			fs = compile(GL_FRAGMENT_SHADER, header(api) + fragment_source);
		}
		catch(...)
		{
			glDeleteShader(vs);
			throw;
		}
		GLuint program = glCreateProgram();
		glAttachShader(program, vs);
		glAttachShader(program, fs);
		glLinkProgram(program);
		glDeleteShader(vs);
		glDeleteShader(fs);

		GLint ok = 0;
		glGetProgramiv(program, GL_LINK_STATUS, &ok);
		if(!ok)
		{
			GLint length = 0;
			glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
			std::vector<char> log(static_cast<std::size_t>(length) + 1);
			glGetProgramInfoLog(program, length, nullptr, log.data());
			glDeleteProgram(program);
			throw std::runtime_error(std::string("shader link failed: ") + log.data());
		}
		return program;
	}
}
