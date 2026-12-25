#include "view.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <algorithm>
#include <glm/gtc/matrix_transform.hpp>
#include <stdexcept>
namespace Riviera {
namespace {
#define GL_FN(type, name) PFNGL##type##PROC name = nullptr
	GL_FN(CREATESHADER, glCreateShader);
	GL_FN(SHADERSOURCE, glShaderSource);
	GL_FN(COMPILESHADER, glCompileShader);
	GL_FN(GETSHADERIV, glGetShaderiv);
	GL_FN(GETSHADERINFOLOG, glGetShaderInfoLog);
	GL_FN(CREATEPROGRAM, glCreateProgram);
	GL_FN(ATTACHSHADER, glAttachShader);
	GL_FN(LINKPROGRAM, glLinkProgram);
	GL_FN(GETPROGRAMIV, glGetProgramiv);
	GL_FN(USEPROGRAM, glUseProgram);
	GL_FN(GETUNIFORMLOCATION, glGetUniformLocation);
	GL_FN(UNIFORM1F, glUniform1f);
	GL_FN(UNIFORM3FV, glUniform3fv);
	GL_FN(UNIFORMMATRIX4FV, glUniformMatrix4fv);
	GL_FN(GENFRAMEBUFFERS, glGenFramebuffers);
	GL_FN(BINDFRAMEBUFFER, glBindFramebuffer);
	GL_FN(FRAMEBUFFERTEXTURE2D, glFramebufferTexture2D);
	GL_FN(CHECKFRAMEBUFFERSTATUS, glCheckFramebufferStatus);
#undef GL_FN
	GLuint program = 0;
	GLuint shadow = 0;
	GLuint fbo = 0;
	constexpr int resolution = 2048;
	const char* vertex = R"GLSL(#version 120
varying vec3 p,n;
varying vec4 tint;
void main(){
 p=gl_Vertex.xyz;
 n=normalize(gl_Normal);
 tint=gl_Color;
 gl_Position=gl_ModelViewProjectionMatrix*gl_Vertex;
}
)GLSL";
	const char* fragment = R"GLSL(#version 120
uniform mat4 sunMatrix;
uniform vec3 eye,sun;
uniform float clockTime,ghost;
uniform sampler2D depth;
varying vec3 p,n;
varying vec4 tint;
float hash(vec2 v){return fract(52.982*fract(dot(v,vec2(.06711056,.00583715))));}
float noise(vec2 st){
 vec2 i=floor(st),f=fract(st);
 f=f*f*(3.-2.*f);
 return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),mix(hash(i+vec2(0,1)),hash(i+vec2(1,1)),f.x),f.y);
}
void main(){
 vec3 ray=normalize(p-eye);
 float d=length(p-eye);
 vec3 normal=dot(ray,n)>0.?-n:n;
 float facing=max(dot(normal,sun),0.);
 vec3 halfDir=normalize(sun-ray);
 vec3 haze=vec3(.72,.883,.99);
 vec3 col=tint.rgb;
 if(tint.a<.1){
 float sky=smoothstep(-.04,.5,ray.y);
 col=mix(haze,vec3(.016,.39,.78),sqrt(sky));
 vec2 uv=ray.xz/max(.04,ray.y)*1.25;
 float cloud=noise(uv)*.55+noise(uv*2.)*.27+noise(uv*4.)*.13+noise(uv*9.)*.05;
 col=mix(col,vec3(1.,.986,.923),smoothstep(.54,.68,cloud)*smoothstep(.015,.22,ray.y)*.86);
 col+=vec3(1.,.72,.4)*pow(max(dot(ray,sun),0.),55.);
 }else if(abs(tint.a-.5)<.03){
 vec2 sea=p.xz*vec2(.18,.58);
 float ripples=noise(sea+clockTime*.75)+noise(sea*2.6-clockTime*.82)*.42;
 col=mix(vec3(.02,.32,.73),vec3(.01,.79,.82),.64*exp(-d*.002)+.23*ripples);
 col+=smoothstep(1.13,1.32,ripples)*vec3(.72,.92,1.);
 col=mix(col,haze,smoothstep(1350.,6200.,d));
 }else{
 vec3 q=(sunMatrix*vec4(p,1.)).xyz*.5+.5;
 float occlusion=0.;
 if(max(abs(q.x-.5),abs(q.y-.5))<.496 && q.z>0. && q.z<1.){
 for(int x=-1;x<=1;x++)for(int y=-1;y<=1;y++){
 float z=texture2D(depth,q.xy+vec2(x,y)/2048.).r;
 occlusion+=step(z+.00032+.00064*(1.-facing),q.z)/9.;
 }
 occlusion*=1.-smoothstep(.4,.495,max(abs(q.x-.5),abs(q.y-.5)));
 }
 vec3 ambient=vec3(.57,.646,.803)+.14*normal.y;
 col*=ambient+vec3(.52,.446,.31)*facing*(1.-occlusion);
 if(tint.a<.3){
 float grain=noise(p.xz*44.)-.5;
 col+=.052*grain+.072*(noise(p.xz*.68)-.5)+.032*(noise(p.xz*6.6)-.5);
 }else if(tint.a<.8 && tint.a>.7){
 col=mix(col,tint.rgb,.6)+.24*pow(1.-abs(dot(ray,normal)),3.);
 col+=.5*pow(max(dot(normal,halfDir),0.),26.);
 
 }else if(tint.a<.8){
 float fresnel=pow(1.-abs(dot(ray,normal)),3.);
 col+=.3*fresnel+pow(max(dot(normal,halfDir),0.),36.)*(1.-occlusion)*.28;
 if(tint.a<.7)col+=vec3(.19,.28,.42)*(.1+max(reflect(ray,normal).y,0.));
 }
 col=mix(col,haze,1.-exp(-max(0.,d-38.)*.00114));
 }
 if(ghost>0.){
 col=mix(col,vec3(.14,1.,.98),.64);
 col+=pow(1.-abs(dot(ray,normal)),2.)*.85;
 }
 gl_FragColor=vec4(col,ghost>0.?ghost:1.);
}
)GLSL";
	GLint location(const char* key) {
		return glGetUniformLocation(program, key);
	}
	void drawSmoke(const Race& game, V axis) {
		if (game.current.frames.size() < 6) {
			return;
		}
		glDepthMask(GL_FALSE);
		glBegin(GL_TRIANGLES);
		for (int i = 3; i < 98 && i < int(game.current.frames.size()); i += 3) {
			auto& f = game.current.frames[game.current.frames.size() - i];
			if (std::abs(f.slip) < .13f) {
				continue;
			}
			float t = i / 100.f;
			auto r = road(f.distance, f.market);
			for (float d : { -1.f, 1.f }) {
				V p = r.at(f.offset, .19f + t * .88f) + right(r.yaw + f.heading + f.slip) * (.86f * d) - forward(r.yaw + f.heading + f.slip) * 1.25f;
				float size = .23f + t * 1.14f;
				for (int j = 0; j < 9; j++) {
					glColor4f(.94f, .95f, 1, .38f * (1 - t));
					glVertex3fv(&p.x);
					glColor4f(1, 1, 1, 0);
					for (int k = 0; k < 2; k++) {
						float a = (j + k) * .69813f;
						V q = p + (axis * cos(a) + V(0, sin(a), 0)) * size;
						glVertex3fv(&q.x);
					}
				}
			}
		}
		glEnd();
		glDepthMask(GL_TRUE);
	}
}
void prepareRenderer() {
#define LOAD(fn)                                                                                                                                     \
	fn = reinterpret_cast<decltype(fn)>(SDL_GL_GetProcAddress(#fn));                                                                                 \
	if (!fn)                                                                                                                                         \
	throw std::runtime_error(#fn)
	LOAD(glCreateShader);
	LOAD(glShaderSource);
	LOAD(glCompileShader);
	LOAD(glGetShaderiv);
	LOAD(glGetShaderInfoLog);
	LOAD(glCreateProgram);
	LOAD(glAttachShader);
	LOAD(glLinkProgram);
	LOAD(glGetProgramiv);
	LOAD(glUseProgram);
	LOAD(glGetUniformLocation);
	LOAD(glUniform1f);
	LOAD(glUniform3fv);
	LOAD(glUniformMatrix4fv);
	LOAD(glGenFramebuffers);
	LOAD(glBindFramebuffer);
	LOAD(glFramebufferTexture2D);
	LOAD(glCheckFramebufferStatus);
#undef LOAD
	program = glCreateProgram();
	auto compile = [](int type, const char* text) {
		GLuint shader = glCreateShader(type);
		glShaderSource(shader, 1, &text, nullptr);
		glCompileShader(shader);
		int ok = 0;
		glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
		if (!ok) {
			char msg[2048] {};
			glGetShaderInfoLog(shader, sizeof(msg), nullptr, msg);
			throw std::runtime_error(msg);
		}
		glAttachShader(program, shader);
	};
	compile(GL_VERTEX_SHADER, vertex);
	compile(GL_FRAGMENT_SHADER, fragment);
	glLinkProgram(program);
	int ok = 0;
	glGetProgramiv(program, GL_LINK_STATUS, &ok);
	if (!ok) {
		throw std::runtime_error("Lighting program failed to link");
	}
	glGenTextures(1, &shadow);
	glBindTexture(GL_TEXTURE_2D, shadow);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, resolution, resolution, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glGenFramebuffers(1, &fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadow, 0);
	glDrawBuffer(GL_NONE);
	glReadBuffer(GL_NONE);
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		throw std::runtime_error("Shadow buffer unavailable");
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	makeFont();
	buildCoast();
}
void render(const Race& game, const View& view, int width, int height) {
	auto& f = game.player;
	auto r = road(f.distance, f.market);
	V pos = r.at(f.offset);
	float yaw = view.cameraYaw;
	V axis = right(yaw);
	V dir = forward(yaw);
	V up(0, 1, 0);
	float velocity = game.speed / 36;
	V eye = pos - dir * (6.42f + .52f * velocity) + up * (2.82f + velocity * .21f);
	V target = pos + dir * 10.f - up * (.82f + 5.f * (grade(f.distance) - .063f));
	V sun = glm::normalize(V(.73f, .85f, .21f));
	V center = pos + dir * 19.f;
	auto light = glm::ortho(-54.f, 54.f, -54.f, 54.f, 1.f, 225.f) * glm::lookAt(center + sun * 110.f, center, up);
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();
	glMatrixMode(GL_PROJECTION);
	glLoadMatrixf(&light[0][0]);
	glEnable(GL_DEPTH_TEST);
	glDisable(GL_BLEND);
	glBindTexture(GL_TEXTURE_2D, 0);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glViewport(0, 0, resolution, resolution);
	glClear(GL_DEPTH_BUFFER_BIT);
	drawCoast(pos, dir, true);
	float roll = game.yawRate * .038f;
	hatchback(f, game.car.brake, roll);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glViewport(0, 0, width, height);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	auto matrix = glm::perspective(glm::radians(57.f + velocity * 4.f), float(width) / height, .13f, 6200.f) * glm::lookAt(eye, target, up);
	glLoadMatrixf(&matrix[0][0]);
	glUseProgram(program);
	glBindTexture(GL_TEXTURE_2D, shadow);
	glUniform3fv(location("eye"), 1, &eye.x);
	glUniform3fv(location("sun"), 1, &sun.x);
	glUniform1f(location("clockTime"), view.clock);
	glUniformMatrix4fv(location("sunMatrix"), 1, GL_FALSE, &light[0][0]);
	glUniform1f(location("ghost"), 0);
	glDepthMask(GL_FALSE);
	glBegin(GL_QUADS);
	glColor4f(1, 1, 1, 0);
	for (float side : { -1.f, 1.f }) {
		for (float sign : { 1.f, -1.f }) {
			V v = eye + dir * 500.f + axis * side * 2500.f + up * sign * side * 1700.f;
			glVertex3fv(&v.x);
		}
	}
	glEnd();
	glDepthMask(GL_TRUE);
	drawCoast(pos, dir, false);
	hatchback(f, game.car.brake, roll);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	if (!game.best.frames.empty() && !game.done()) {
		Frame ghost = game.best.sample(game.current.time());
		float separation = glm::distance(pos, road(ghost.distance, ghost.market).at(ghost.offset));
		if (separation > .62f && glm::dot(road(ghost.distance, ghost.market).at(ghost.offset) - pos, dir) > -2.3f) {
			glUniform1f(location("ghost"), std::min(.52f, (separation - .62f) * .18f));
			hatchback(ghost, 0, 0);
		}
	}
	glUseProgram(0);
	drawSmoke(game, axis);
	glDisable(GL_DEPTH_TEST);
	hud(game, view, width, height);
}
}
