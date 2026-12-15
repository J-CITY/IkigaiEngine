#pragma once

struct aiScene;

namespace IKIGAI::SKELETON {
class Skeleton;
struct Animation;
}

namespace IKIGAI::RESOURCES {
// The offline cooker and the VFS loader must agree on FBX bone order and bind transforms.
bool importAssimpSkeleton(const aiScene* scene, SKELETON::Skeleton& outSkeleton);
bool importAssimpAnimation(const aiScene* scene, SKELETON::Skeleton& skeleton, SKELETON::Animation& outAnimation);
}
