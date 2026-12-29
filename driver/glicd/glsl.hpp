// From GLSL to HLSL, one stage at a time. What the stages of a program share (where uniforms lie, which picture is in
// which place, what goes from one stage to the next) is known only when they are linked, so a stage is kept as its parts.
//
// A matrix is kept with GLSL's columns as HLSL's rows: m[i] is then the same in both, constructors have the same
// order, and only products turn around.
#pragma once
#include <map>
#include <string>
#include <vector>

namespace glsl {

enum class Stage { Vertex, Fragment };
enum class Base { Void, Float, Int, Uint, Bool, Sampler, Struct };

struct Type {
    Base base = Base::Void;
    int cols = 1, rows = 1;    // a vector has one column
    int of = -1;               // the struct
    std::string sampler;       // "sampler2DShadow"
    std::vector<int> dims;     // of an array, the outermost first; 0: not said

    bool number() const { return base != Base::Void && base != Base::Sampler && base != Base::Struct && dims.empty(); }
    bool matrix() const { return cols > 1 && dims.empty(); }
    bool scalar() const { return number() && cols == 1 && rows == 1; }
    bool vector() const { return number() && cols == 1 && rows > 1; }
    int size() const { return cols * rows; }
    bool operator==(const Type&) const = default;
};

struct Member { std::string name; Type type; bool row_major = false; int offset = 0; };
struct Struct { std::string name; std::vector<Member> members; int size = 0; };

struct Variable {
    std::string name;          // as in GLSL
    Type type;
    int location = -1;         // said in the shader
    bool flat = false, centroid = false, noperspective = false;
    std::vector<double> value; // a uniform's first value
};
struct Block { std::string name, instance; std::vector<Member> members; int size = 0, binding = -1; };

struct Shader {
    Stage stage = Stage::Vertex;
    int version = 110;
    std::string error;                    // empty: all well
    std::vector<Struct> structs;
    std::vector<Variable> in, out, uniforms, samplers;
    std::vector<Block> blocks;
    std::string body;                     // globals and functions
    std::map<std::string, bool> uses;     // names of GLSL's own that occur: "gl_FragCoord"
};

// The text comes without directives (the preprocessor has seen it).
Shader translate(Stage stage, int version, const std::string& text);

struct Place { std::string name; Type type; int offset = 0, size = 0; std::vector<double> value; };   // a uniform in the buffer
// One that can be asked for by name: "lights[1].dir", with its array's elements.
struct Leaf { std::string name; Type type; bool array = false; int count = 1, offset = 0, stride = 0; bool row_major = false; int block = -1; };
struct Linked {
    std::string error;
    std::string vertex, fragment;         // HLSL, entry "main"
    std::vector<Variable> attributes;     // with their location; the semantic is ATTR<location>
    std::vector<Place> uniforms;
    std::vector<Leaf> leaves;             // of the uniforms, then of the blocks (block: their place in `blocks`)
    int uniform_bytes = 0;
    std::vector<Variable> samplers;       // location: the first register
    std::vector<Block> blocks;            // binding: the register, from 1
};
// `bound`: places that the program has asked for by glBindAttribLocation.
Linked link(const Shader& vertex, const Shader& fragment, const std::map<std::string, int>& bound, bool no_gradients = false);

int std140(const std::vector<Struct>& structs, const Type& t, int* align);  // bytes

}  // namespace glsl
