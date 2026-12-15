#include "assimpAnimation.h"
#include "skeletalModule/skeleton.h"
#include <assimp/scene.h>
#include <unordered_set>

namespace IKIGAI::RESOURCES {
namespace {
	void buildBoneListImpl(
		aiNode* node, const aiScene* scene, std::vector<aiBone*>& tempBoneList, std::unordered_set<std::string>& boneMap, uint32_t& numJoints) {
		for (unsigned int i = 0; i < node->mNumMeshes; i++) {
			aiMesh* currentMesh = scene->mMeshes[node->mMeshes[i]];

			for (unsigned int j = 0; j < currentMesh->mNumBones; j++) {
				std::string boneName = std::string(currentMesh->mBones[j]->mName.C_Str());
				if (boneMap.find(boneName) == boneMap.end()) {
					if (numJoints < tempBoneList.size()) {
						tempBoneList[numJoints] = currentMesh->mBones[j];
					}
					else {
						tempBoneList.push_back(currentMesh->mBones[j]);
					}
					numJoints++;
					boneMap.insert(boneName);
				}
			}
		}

		for (unsigned int i = 0; i < node->mNumChildren; i++) {
			buildBoneListImpl(node->mChildren[i], scene, tempBoneList, boneMap, numJoints);
		}
	}

	void buildSkeletonImpl(
		aiNode* node, const aiScene* scene, std::vector<aiBone*>& tempBoneList, uint32_t numJoints, IKIGAI::SKELETON::Skeleton& outSkeleton) {
		std::string nodeName = IKIGAI::SKELETON::trimmedName(node->mName.C_Str());

		for (uint32_t i = 0; i < numJoints; i++) {
			std::string boneName = IKIGAI::SKELETON::trimmedName(tempBoneList[i]->mName.C_Str());

			if (boneName == nodeName) {
				IKIGAI::SKELETON::Joint joint;

				joint.name = boneName;
				aiVector3D bindScale, bindPosition;
				aiQuaternion bindRotation;
				node->mTransformation.Decompose(bindScale, bindRotation, bindPosition);
				joint.bindPose.translation = { bindPosition.x, bindPosition.y, bindPosition.z };
				joint.bindPose.rotation = { bindRotation.x, bindRotation.y, bindRotation.z, bindRotation.w };
				joint.bindPose.scale = { bindScale.x, bindScale.y, bindScale.z };
				auto& m = tempBoneList[i]->mOffsetMatrix;
				joint.offsetTransform
					= IKIGAI::MATH::Matrix4f(m.a1, m.a2, m.a3, m.a4, m.b1, m.b2, m.b3, m.b4, m.c1, m.c2, m.c3, m.c4, m.d1, m.d2, m.d3, m.d4);

				aiNode* parent = node->mParent;
				int index = -1;

				while (parent) {
					index = outSkeleton.findJointIndex(IKIGAI::SKELETON::trimmedName(parent->mName.C_Str()));

					if (index == -1) {
						parent = parent->mParent;
					}
					else {
						break;
					}
				}

				joint.parentIndex = index;
				outSkeleton.joints().push_back(joint);
				break;
			}
		}

		for (unsigned int i = 0; i < node->mNumChildren; i++) {
			buildSkeletonImpl(node->mChildren[i], scene, tempBoneList, numJoints, outSkeleton);
		}
	}
}

bool importAssimpSkeleton(const aiScene* scene, SKELETON::Skeleton& outSkeleton) {
	if (!scene || !scene->mRootNode) {
		return false;
	}
	std::vector<aiBone*> tempBoneList(256);
	std::unordered_set<std::string> boneMap;

	uint32_t numJoints = 0;
	buildBoneListImpl(scene->mRootNode, scene, tempBoneList, boneMap, numJoints);

	outSkeleton.setNumJoints(numJoints);
	outSkeleton.joints().reserve(numJoints);

	buildSkeletonImpl(scene->mRootNode, scene, tempBoneList, numJoints, outSkeleton);
	return true;
}

bool importAssimpAnimation(const aiScene* scene, SKELETON::Skeleton& skeleton, SKELETON::Animation& outAnimation) {
	if (!scene || !scene->mAnimations || scene->mNumAnimations == 0) {
		return false;
	}

	aiAnimation* anim = scene->mAnimations[0];
	if (!anim || anim->mNumChannels == 0 || !anim->mChannels || anim->mTicksPerSecond <= 0) {
		return false;
	}

	outAnimation.channels.resize(skeleton.getNumJolts());
	outAnimation.name = std::string(anim->mName.C_Str());
	outAnimation.duration = anim->mDuration / anim->mTicksPerSecond;
	outAnimation.durationInTicks = anim->mDuration;
	outAnimation.ticksPerSecond = anim->mTicksPerSecond;
	outAnimation.keyframeCount = anim->mChannels[0]->mNumPositionKeys;

	for (unsigned int i = 0; i < anim->mNumChannels; ++i) {
		aiNodeAnim* channel = anim->mChannels[i];
		std::string channelName = SKELETON::trimmedName(channel->mNodeName.C_Str());

		int jointIndex = skeleton.findJointIndex(channelName);
		if (jointIndex == -1) {
			continue;
		}

		outAnimation.channels[jointIndex].jointName = channelName;

		auto& output = outAnimation.channels[jointIndex];
		output.translationKeyframes.clear();
		output.rotationKeyframes.clear();
		output.scaleKeyframes.clear();
		output.translationKeyframes.reserve(channel->mNumPositionKeys);
		for (unsigned int j = 0; j < channel->mNumPositionKeys; ++j) {
			const auto& key = channel->mPositionKeys[j];
			output.translationKeyframes.push_back({ key.mTime, { key.mValue.x, key.mValue.y, key.mValue.z } });
		}
		output.rotationKeyframes.reserve(channel->mNumRotationKeys);
		for (unsigned int j = 0; j < channel->mNumRotationKeys; ++j) {
			const auto& key = channel->mRotationKeys[j];
			output.rotationKeyframes.push_back({ key.mTime, { key.mValue.x, key.mValue.y, key.mValue.z, key.mValue.w } });
		}
		output.scaleKeyframes.reserve(channel->mNumScalingKeys);
		for (unsigned int j = 0; j < channel->mNumScalingKeys; ++j) {
			const auto& key = channel->mScalingKeys[j];
			output.scaleKeyframes.push_back({ key.mTime, { key.mValue.x, key.mValue.y, key.mValue.z } });
		}
	}
	return true;
}
}
