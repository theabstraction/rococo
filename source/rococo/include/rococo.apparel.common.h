// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// Rococo apparel: the style enums shared by several garments, the triangle paint overrides, the doll the apparel is fitted to, and the skin link debug data

#include <rococo.apparel.h>
#include <rococo.maths.h>
#include <rococo.strings.h>
#include <rococo.tailor.h>

namespace Rococo::Apparel
{
	using Rococo::Strings::HString;

	// ---- Style settings, shared with the animatrix, which names them as it always did ----

	enum class EGarmentColour : int32
	{
		MatchBodice = 0,
		White,
		Black,
		Red,
		Blue,
		Green,
		Navy,
		Gold,
		Count
	};

	// Procedural fabric weave shader for the tailored shirt
	enum class EShirtWeave : int32
	{
		Plain = 0,       // 1x1 plain weave (cotton broadcloth / linen)
		Twill = 1,       // 2/2 diagonal twill (denim / chino)
		Herringbone = 2, // Reversing 2/2 chevron twill (wool / tweed suiting)
		Basket = 3       // 2x2 paired-yarn basket weave (oxford / mat)
	};

	// Per-triangle colour override applied by the triangle painter
	struct TriangleColourOverride
	{
		int32 triangleIndex = -1;
		RGBAb colour{ 255, 255, 255, 255 };
	};

	enum class EGarmentPaintTarget : int32
	{
		Shirt = 0,
		Trousers = 1,
		Shoes = 2,
		Tights = 3,
		Bodywear = 4,
		Count = 5
	};

	// Fill mode for the Shoe Design mesh painter
	enum class EShoePaintFillMode : int32
	{
		Triangle = 0,
		Quad = 1,
		Ring = 2,
		Column = 3,
		Count = 4
	};

	// The doll the apparel is fitted to, in the bind model space of its body
	struct DollApparelSource
	{
		const Dolls::Geometry::ISubModel* body = nullptr;          // The body sub model, whose bones are the skeleton the garments are skinned to
		Dolls::Skinning::ISkeletonPose* pose = nullptr;            // The body's pose, for the bind positions of the capsule bones and for skinning. Shoes need it only to pose
		const Dolls::Geometry::ISubModel* const* appendages = nullptr; // Skin appendages whose surfaces join the body's, such as a face. Null entries are skipped. Leave out hair
		int32 appendageCount = 0;
		cstr leftLeg = "";                 // The leg chains of the doll file, root first, hip to ankle: the last bone is the foot
		cstr rightLeg = "";
		Vec3 modelForward{ 1, 0, 0 };      // The direction the doll faces in its bind model space
		const Dolls::Weapons::BodyCapsuleSettings* capsules = nullptr; // (BodyCapsule ...) of the doll file: the capsules the shirts and trousers are drafted and settled on
		int32 capsuleCount = 0;
		const cstr* appendageFoldHelpers = nullptr;       // Optional fold helpers of each appendage, parallel to appendages
		const uint64* appendageSkippedSections = nullptr; // Optional bits of hidden or alpha-clipped appendage sections, parallel to appendages
	};

	// What the skin link debug draw of a skinned garment shows
	enum class ESkinLinkDebug : int32
	{
		Off = 0,
		All,               // A rod from every cloth particle to the body point it took its skin weights from
		SeamsAndSuspects   // Only the seam particles (such as the armholes) and the suspect links: mismatched, fallback, unmatched or longer than 3 cm
	};

	// The body points a skinned garment took its skin weights from, for the skin link debug draw, as posed at the last UpdateSkinLinks
	struct SkinLinks
	{
		const Tailor::SkinTransferDebugLink* links = nullptr;
		int32 linkCount = 0;
		const Vec3* clothPositions = nullptr;  // The garment particles, skinned
		int32 clothCount = 0;
		const Vec3* bodyPositions = nullptr;   // The body and appendage vertices, skinned by UpdateSkinLinks
		int32 bodyCount = 0;
		const Maths::Triangulation::IndexTriangle* bodyTriangles = nullptr;
		int32 bodyTriangleCount = 0;
	};

	// Outer garment triangles in the doll's bind model space, for attaching buttons. kind is the shirt material kind; for bodywear 0 is the garment and 1 the mesh bodysuit
	struct AttachmentCorner
	{
		Vec3 position{ 0, 0, 0 };
		Vec3 normal{ 0, 0, 1 };
		int32 bone[4] = { 0, 0, 0, 0 }; // Bone indices of the body, or of the appendage named by AttachmentTriangle::appendage
		float weight[4] = { 0, 0, 0, 0 };
	};

	struct AttachmentTriangle
	{
		AttachmentCorner corner[3];
		int32 particle[3] = { -1, -1, -1 };
		int32 appendage = -1;
		int32 source = 0; // Triangle index in a live cloth shirt
		uint8 kind = 0;
	};

	// The base triangles of a skinned shirt, whose Phong-tessellated outer face is what the renderer draws
	struct ShirtAttachment
	{
		uint64 revision = 0;
		const Vec3* bind = nullptr;
		const Vec3* unlayeredBind = nullptr;
		const Vec3* bindNormals = nullptr;       // The lowered or raised boning is included in bind and current
		const Vec3* current = nullptr;
		const Vec3* currentNormals = nullptr;
		const float* seamProfile = nullptr;
		float seamDepth = 0.0f;
		int32 particleCount = 0;
		const int32* corners = nullptr;
		const uint8* kinds = nullptr;
		int32 triangleCount = 0;
		bool curved = false;
		bool tucked = false;
		float tuckCutoff = 0.0f;
		float faceOffset = 0.0f;
		Vec3 up{ 0, 0, 1 };
	};
}
