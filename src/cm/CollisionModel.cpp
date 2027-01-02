/*
===========================================================================

openQ4
Copyright (C) 2026 DarkMatter Productions

This file is part of openQ4, licensed under the GNU General Public License
version 3 or later.

===========================================================================
*/

#include "CollisionModel_local.h"

namespace {

const cm_polygon_t *FindPolygonByFeatureIndex( const cm_node_t *root, int featureIndex ) {
	if ( root == NULL || featureIndex <= 0 ) {
		return NULL;
	}

	for ( const cm_polygonRef_t *ref = root->polygons; ref != NULL; ref = ref->next ) {
		if ( ref->p != NULL && ref->p->featureIndex == featureIndex ) {
			return ref->p;
		}
	}

	if ( root->planeType == -1 ) {
		return NULL;
	}

	const cm_polygon_t *found = FindPolygonByFeatureIndex( root->children[0], featureIndex );
	if ( found != NULL ) {
		return found;
	}

	return FindPolygonByFeatureIndex( root->children[1], featureIndex );
}

size_t SafeCountToSize( int count ) {
	return ( count > 0 ) ? static_cast<size_t>( count ) : 0u;
}

} // namespace

const char *idCollisionModelLocal::GetName( void ) const {
	return name.c_str();
}

bool idCollisionModelLocal::GetBounds( idBounds &outBounds ) const {
	outBounds = bounds;
	return true;
}

bool idCollisionModelLocal::GetContents( int &outContents ) const {
	outContents = contents;
	return true;
}

bool idCollisionModelLocal::GetVertex( int vertexNum, idVec3 &vertex ) const {
	if ( vertices == NULL || numVertices <= 0 || vertexNum < 0 || vertexNum >= numVertices ) {
		common->Printf( "idCollisionModelLocal::GetVertex: invalid vertex number %d\n", vertexNum );
		return false;
	}

	vertex = vertices[vertexNum].p;
	return true;
}

bool idCollisionModelLocal::GetEdge( int edgeNum, idVec3 &start, idVec3 &end ) const {
	if ( edges == NULL || vertices == NULL || numEdges <= 0 || numVertices <= 0 ||
		edgeNum <= -numEdges || edgeNum >= numEdges ) {
		common->Printf( "idCollisionModelLocal::GetEdge: invalid edge number %d\n", edgeNum );
		return false;
	}

	const int absEdge = abs( edgeNum );
	const int v0 = edges[absEdge].vertexNum[0];
	const int v1 = edges[absEdge].vertexNum[1];
	if ( v0 < 0 || v0 >= numVertices || v1 < 0 || v1 >= numVertices ) {
		common->Printf( "idCollisionModelLocal::GetEdge: invalid edge vertex (%d, %d)\n", v0, v1 );
		return false;
	}

	start = vertices[v0].p;
	end = vertices[v1].p;
	return true;
}

bool idCollisionModelLocal::GetPolygon( int polygonNum, idFixedWinding &winding ) const {
	if ( edges == NULL || vertices == NULL || numEdges <= 0 || numVertices <= 0 ) {
		return false;
	}

	const cm_polygon_t *poly = FindPolygonByFeatureIndex( node, polygonNum );
	if ( poly == NULL ) {
		common->Printf( "idCollisionModelLocal::GetPolygon: invalid polygon feature %d\n", polygonNum );
		return false;
	}

	winding.Clear();
	for ( int i = 0; i < poly->numEdges; ++i ) {
		const int edgeNum = poly->edges[i];
		if ( edgeNum <= -numEdges || edgeNum >= numEdges ) {
			return false;
		}
		const int vertexIndex = edges[abs( edgeNum )].vertexNum[INTSIGNBITSET( edgeNum )];
		if ( vertexIndex < 0 || vertexIndex >= numVertices ) {
			return false;
		}
		winding += vertices[vertexIndex].p;
	}

	return true;
}

void idCollisionModelLocal::DrawModel( const idVec3 &modelOrigin, const idMat3 &modelAxis, const idVec3 &viewOrigin, const float radius ) {
	if ( node == NULL ) {
		return;
	}

	if ( cm_drawColor.IsModified() ) {
		sscanf( cm_drawColor.GetString(), "%f %f %f %f", &cm_color.x, &cm_color.y, &cm_color.z, &cm_color.w );
		cm_drawColor.ClearModified();
	}

	const idVec3 localViewPos = ( viewOrigin - modelOrigin ) * modelAxis.Transpose();
	collisionModelManagerLocal.DrawNodePolygons( this, node, modelOrigin, modelAxis, localViewPos, radius );
}

void idCollisionModelLocal::ModelInfo( void ) {
	common->Printf( "%6i vertices (%zu KB)\n", numVertices, ( SafeCountToSize( numVertices ) * sizeof( cm_vertex_t ) ) >> 10 );
	common->Printf( "%6i edges (%zu KB)\n", numEdges, ( SafeCountToSize( numEdges ) * sizeof( cm_edge_t ) ) >> 10 );
	common->Printf( "%6i polygons (%i KB)\n", numPolygons, polygonMemory >> 10 );
	common->Printf( "%6i brushes (%i KB)\n", numBrushes, brushMemory >> 10 );
	common->Printf( "%6i nodes (%zu KB)\n", numNodes, ( SafeCountToSize( numNodes ) * sizeof( cm_node_t ) ) >> 10 );
	common->Printf( "%6i polygon refs (%zu KB)\n", numPolygonRefs, ( SafeCountToSize( numPolygonRefs ) * sizeof( cm_polygonRef_t ) ) >> 10 );
	common->Printf( "%6i brush refs (%zu KB)\n", numBrushRefs, ( SafeCountToSize( numBrushRefs ) * sizeof( cm_brushRef_t ) ) >> 10 );
	common->Printf( "%6i internal edges\n", numInternalEdges );
	common->Printf( "%6i sharp edges\n", numSharpEdges );
	common->Printf( "%6i contained polygons removed\n", numRemovedPolys );
	common->Printf( "%6i polygons merged\n", numMergedPolys );
	common->Printf( "%6i KB total memory used\n", usedMemory >> 10 );
}
