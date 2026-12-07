#pragma once

#include <RmlUi/Core/Math.h>
#include <RmlUi/Core/MeshUtilities.h>
#include <RmlUi/Core/Span.h>
#include <RmlUi/Core/Types.h>
#include <RmlUi/Core/Vertex.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace Folio
{
	/// Keeps a background's or border's antialiasing skirt a screen pixel wide under any transform.
	///
	/// RmlUi generates the skirt in the element's own space, so a skew, a scale or a perspective tilt makes the ramp
	/// narrower or wider on screen than the pixel it was meant to be, and a shallow edge steps. Patch 0030 marks each
	/// skirt vertex with the two edge normals meeting at it; a renderer drawing under a transform that distorts moves
	/// those vertices so that every edge's ramp spans the antialias width on screen, measured across the edge. Both
	/// renderers call this, so the two cannot disagree. Geometry drawn without such a transform is drawn as generated,
	/// which leaves a border's inner skirt with no width and its inner edge hard, as it is axis-aligned.
	namespace EdgeSkirt
	{
		/// One marked vertex, decoded.
		struct FVertex
		{
			int Index = 0;
			/// The boundary point the skirt leaves from, in the geometry's own space.
			Rml::Vector2f Ring;
			Rml::Vector2f NormalIn;
			Rml::Vector2f NormalOut;
			/// The antialias width the geometry was generated with.
			float Width = 0.0f;
		};

		inline bool IsMarked(const Rml::Vertex& Vertex)
		{
			return Vertex.colour.alpha == 0 && std::abs(Vertex.tex_coord.x) > Rml::MeshUtilities::BackgroundSkirtMarker * 0.5f;
		}

		/// The width a geometry's skirt was generated with. RmlUi generates a mesh and the renderer compiles it in the
		/// same frame, so reading it at compile time reads the width that mesh used.
		inline float CurrentWidth()
		{
			return Rml::MeshUtilities::GetBackgroundAntialiasWidth();
		}

		/// Every marked vertex, for geometry generated with an antialias width of Width.
		inline void Collect(Rml::Span<const Rml::Vertex> Vertices, float Width, std::vector<FVertex>& Out)
		{
			Out.clear();
			if (Width <= 0.0f)
			{
				return;
			}
			for (int Index = 0; Index < int(Vertices.size()); ++Index)
			{
				const Rml::Vertex& Vertex = Vertices[Index];
				if (!IsMarked(Vertex))
				{
					continue;
				}
				// A positive marker was generated Width out from the boundary, a negative one on it.
				const bool bOffset = Vertex.tex_coord.x > 0.0f;
				const float AngleIn = Vertex.tex_coord.x
					- (bOffset ? Rml::MeshUtilities::BackgroundSkirtMarker : -Rml::MeshUtilities::BackgroundSkirtMarker);
				const float AngleOut = Vertex.tex_coord.y;
				FVertex Skirt;
				Skirt.Index = Index;
				Skirt.NormalIn = Rml::Vector2f(std::cos(AngleIn), std::sin(AngleIn));
				Skirt.NormalOut = Rml::Vector2f(std::cos(AngleOut), std::sin(AngleOut));
				Skirt.Ring = bOffset ? Vertex.position - (Skirt.NormalIn + Skirt.NormalOut).Normalise() * Width : Vertex.position;
				Skirt.Width = Width;
				Out.push_back(Skirt);
			}
		}

		/// Whether Matrix does more than translate, so that skirts drawn under it need placing.
		inline bool Distorts(const Rml::Matrix4f& M)
		{
			constexpr float Tolerance = 1.0e-5f;
			const float W = std::abs(M[3][3]) > Tolerance ? M[3][3] : 1.0f;
			return std::abs(M[0][0] / W - 1.0f) > Tolerance || std::abs(M[1][1] / W - 1.0f) > Tolerance
				|| std::abs(M[0][1]) > Tolerance || std::abs(M[1][0]) > Tolerance
				|| std::abs(M[0][3]) > Tolerance || std::abs(M[1][3]) > Tolerance;
		}

		/// Where Skirt goes, in the geometry's own space, when drawn at Translation under Matrix (RmlUi's transform,
		/// perspective included): far enough out that each edge's ramp spans Width screen units across the edge.
		inline Rml::Vector2f Place(const FVertex& Skirt, const Rml::Matrix4f& Matrix, Rml::Vector2f Translation)
		{
			const Rml::Matrix4f& M = Matrix;
			const Rml::Vector2f P = Skirt.Ring + Translation;
			const float X = M[0][0] * P.x + M[1][0] * P.y + M[3][0];
			const float Y = M[0][1] * P.x + M[1][1] * P.y + M[3][1];
			const float W = std::max(M[0][3] * P.x + M[1][3] * P.y + M[3][3], 1.0e-3f);

			// The screen Jacobian of the projection at the ring point, columns d/dx and d/dy.
			const Rml::Vector2f Screen(X / W, Y / W);
			const Rml::Vector2f Dx = (Rml::Vector2f(M[0][0], M[0][1]) - Screen * M[0][3]) / W;
			const Rml::Vector2f Dy = (Rml::Vector2f(M[1][0], M[1][1]) - Screen * M[1][3]) / W;
			const float Determinant = std::abs(Dx.x * Dy.y - Dx.y * Dy.x);

			// Local distance along an edge's normal that covers one screen unit across the edge: the screen length of
			// the edge's tangent over the area scale. Capped, so an element seen edge-on keeps a finite skirt.
			constexpr float MaxStretch = 64.0f;
			const auto Reach = [&](Rml::Vector2f Normal)
			{
				const Rml::Vector2f Along = Dx * -Normal.y + Dy * Normal.x;
				const float Length = std::sqrt(Along.x * Along.x + Along.y * Along.y);
				return Skirt.Width * (Determinant * MaxStretch > Length ? Length / Determinant : MaxStretch);
			};
			const float In = Reach(Skirt.NormalIn);
			const float Out = Reach(Skirt.NormalOut);

			// The offset as far from each edge as that edge's reach: a mitre, or a plain push along the normal where
			// the two edges are one straight line.
			const Rml::Vector2f A = Skirt.NormalIn;
			const Rml::Vector2f B = Skirt.NormalOut;
			const float Cross = A.x * B.y - A.y * B.x;
			if (std::abs(Cross) < 1.0e-4f)
			{
				return Skirt.Ring + (A + B).Normalise() * (0.5f * (In + Out));
			}
			return Skirt.Ring + Rml::Vector2f((In * B.y - Out * A.y) / Cross, (A.x * Out - B.x * In) / Cross);
		}
	}
}
