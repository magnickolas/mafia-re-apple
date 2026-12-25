// The 4ds loader (PS2 load4ds.cpp; names PS2's unless noted), at 0x10060c40-0x10061800 in the original: the header's
// zero vector's $E, the target list's, then LoadImage, LoadMeshImage, the PC's LoadShadowImage and, out of line for
// it, C_list<S_vector>::reserve. No precompiled header (#pragma hdrstop first, see I3d_area.cpp): the zero vector's
// $E comes first (0x10060c40), before the target list's (0x10060c60), as in .CRT$XCU; V3.93.2's /YX put it last.
// The .bss: the globals and the vector in VC6's hash order (ImageErrFlg, ShadowInfo, the vector, LoadImageHandle,
// SaveImageFile, ImageFileName, LoadTargetList), SaveImageFile 3.76's file for saving an image, nothing in 1.2 reads.
#if !defined(ENGINE_VERSION) || ENGINE_VERSION >= 3934  // 1.1 and 1.2 (ls3df.h, included below, sets 1.2's default)
#pragma hdrstop
#endif
#include "I3D/I3D.h"
#include "I3D/mesh/I3d_anim_material.h"
#include "IGraph/IGraph.h"
#include "rw_data.h"

#include <stdio.h>
#include <string.h>
#ifdef __APPLE__
#include <math.h>
#include <algorithm>
#include <vector>
#endif

// The 4ds loader's state, which the frames' LoadImage functions read from and set: the error, the file and its name
// GLOBAL: LS3DF 0x101c3be4
// GLOBAL: LS3DF11 0x101c0cf4
LS3D_RESULT ImageErrFlg;

// GLOBAL: LS3DF 0x101c3bfc
// GLOBAL: LS3DF11 0x101c0d0c
int LoadImageHandle;

// GLOBAL: LS3DF 0x101c3c00
// GLOBAL: LS3DF11 0x101c0d10
FILE *SaveImageFile;

// GLOBAL: LS3DF 0x101c3c04
// GLOBAL: LS3DF11 0x101c0d14
const char *ImageFileName;

// GLOBAL: LS3DF 0x101c3c08
// GLOBAL: LS3DF11 0x101c0d18
C_list<I3D_target *> LoadTargetList;

// A .6ds file's counts (PC only, the names are guesses), read at once: its vertices, its faces' indices and its parts.
// The name is chosen for the .bss order (VC6's hash puts it before the zero vector, after ImageErrFlg).
struct S_shadow_info {
    ushort num_verts;
    ushort num_indices;
    ushort num_parts;
};

// GLOBAL: LS3DF 0x101c3be8
// GLOBAL: LS3DF11 0x101c0cf8
static S_shadow_info ShadowInfo;

// A level's vertex count in the file that means no vertices: texture coordinates for the first level's vertices (the
// name is a guess)
#define LEVEL_UVS_ONLY 0xffff

// The visuals' types by their index in the file (PC only, the name is a guess; PS2's types are the indices)
// GLOBAL: LS3DF 0x100a915c
// GLOBAL: LS3DF11 0x100a62c4
static I3D_VISUAL_TYPE VisualTypes[] = {
    I3D_VISUAL_OBJECT, I3D_VISUAL_LIT_OBJECT, I3D_VISUAL_SINGLEMESH, I3D_VISUAL_SINGLEMORPH, I3D_VISUAL_BILLBOARD,
    I3D_VISUAL_MORPH, I3D_VISUAL_LENSF, I3D_VISUAL_PROJECTOR, I3D_VISUAL_MIRROR,
};

#ifdef __APPLE__
// The frame LoadImage is loading
static int LoadFrameIndex;
#endif

// Loads a .4ds file: its materials, then its frames, each linked to its parent (by its 1-based index) and loading its
// own data (the frames' LoadImage functions), then the targets' frames. The frames stay in LoadFramy for the caller;
// the materials are released, the meshes keep them. PS2's also builds the single meshes; the PC's never compares the
// timestamp.
// FUNCTION: LS3DF 0x10060cb0
// FUNCTION: LS3DF11 0x1005df90
LS3D_RESULT LoadImage(const char *file_name, const FILETIME *time)
{
    LoadFramu = 0;
    LoadMaterialu = 0;
    LoadAnimCount = 0;
    LoadTargetList.reset();
    if (!file_name || !*file_name)
        return I3DERR_INVALIDPARAMS;
    LoadImageHandle = dtaOpen(file_name, false);
    if (LoadImageHandle < 0)
        return I3DERR_NOFILE;
    char id[4];
    id[0] = 0;
    dtaRead(LoadImageHandle, id, 4);
    if (strcmp(id, "4DS")) {
        dtaClose(LoadImageHandle);
        return I3DERR_FILECORRUPTED;
    }
    int version = 0;
    dtaRead(LoadImageHandle, &version, 2);
    if (version != I3D_4DS_VERSION) {
        dtaClose(LoadImageHandle);
        return I3DERR_BADVERSION;
    }
    FILETIME ft;
    dtaRead(LoadImageHandle, &ft, sizeof(ft));
    ImageFileName = file_name;
    ImageErrFlg = I3D_OK;
    dtaRead(LoadImageHandle, &LoadMaterialu, 2);
    int i;
    for (i = 0; i < LoadMaterialu; i++) {
        LoadProgress((float)(i / 2) / LoadMaterialu);
        uint flags;
        dtaRead(LoadImageHandle, &flags, 4);
        I3D_material *mat;
        if (flags & MATF_ANIMATED) {
            I3D_anim_material *amat = pI3DDriver->CreateAnimMaterial();
            if (!amat) {
                dbgPrintf("!! Anim. Material not created  LoadImage() %s", file_name);
                ImageErrFlg = I3DERR_OUTOFMEM;
                break;
            }
            amat->flags = flags;
            amat->LoadImage();
            mat = amat;
        } else {
            mat = pI3DDriver->CreateMaterial();
            if (!mat) {
                dbgPrintf("!! Material not created  LoadImage() %s", file_name);
                ImageErrFlg = I3DERR_OUTOFMEM;
                break;
            }
            mat->flags = flags;
            mat->LoadImage();
        }
        LoadMaterialy[i] = mat;
        if (ImageErrFlg) {
            dbgPrintf("!! Error: %s while loading material ID:%d  %s", I3DGetResultMessage(ImageErrFlg), i + 1,
                file_name);
            break;
        }
    }
    LoadMaterialu = i;
    if (!ImageErrFlg) {
        dtaRead(LoadImageHandle, &LoadFramu, 2);
        int j;
        for (j = 0; j < LoadFramu; j++) {
            LoadProgress((float)(j / 2) / LoadFramu + .5f);
            int type = 0;
            dtaRead(LoadImageHandle, &type, 1);
            I3D_frame *frm;
            if (type == FRAME_VISUAL) {
                uint vtype = 0;
                dtaRead(LoadImageHandle, &vtype, 1);
                if (vtype >= sizeof(VisualTypes) / sizeof(VisualTypes[0])) {
                    dbgPrintf("!! Invalid visual type:%d  LoadImage() %s", vtype, file_name);
                    ImageErrFlg = I3DERR_FILECORRUPTED;
                    break;
                }
                I3D_visual *vis = pI3DDriver->CreateVisual(VisualTypes[vtype]);
                if (!vis) {
                    ImageErrFlg = I3DERR_GENERIC;
                    break;
                }
                // The file's flags word, vis_flags' low half
                dtaRead(LoadImageHandle, &vis->vis_flags, 2);
                vis->vis_flags &= ~(VISF_DEST_LIGHT_VALID | VISF_INV_MAT_VALID);
                frm = vis;
            } else {
                if (type >= FRAME_LAST) {
                    ImageErrFlg = I3DERR_FILECORRUPTED;
                    break;
                }
                frm = pI3DDriver->CreateFrame((I3D_FRAME_TYPE)type);
                if (!frm) {
                    ImageErrFlg = I3DERR_GENERIC;
                    break;
                }
            }
            int parent = 0;
            dtaRead(LoadImageHandle, &parent, 2);
            if (parent) {
                if (parent > j) {
                    dbgPrintf("!! Invalid parent ID:%d  LoadImage() %s", parent, file_name);
                    ImageErrFlg = I3DERR_FILECORRUPTED;
                    break;
                }
                frm->LinkTo(LoadFramy[parent - 1], 0);
            }
            LoadFramy[j] = frm;
#ifdef __APPLE__
            LoadFrameIndex = j;
#endif
            frm->LoadImage();
            if (ImageErrFlg)
                break;
        }
        LoadFramu = j;
        dtaRead(LoadImageHandle, &LoadAnimCount, 1);
    }
    // The targets' lists hold their frames' indices: an index past the frames loaded is an error, 0 none. Removing one
    // moves the list's last frame into its place, so the pointer stays. The list is tested before its count is read
    // for the loop, as each target's count is read before its frames.
    if (LoadTargetList.size()) {
        I3D_target **pt = LoadTargetList.begin();
        for (int n = LoadTargetList.size(); n--; pt++) {
            int k = (*pt)->frames.size();
            I3D_frame **pf = (*pt)->frames.begin();
            while (k--) {
                int index = (int)(ptr_int)*pf;
                if (index > LoadFramu) {
                    ImageErrFlg = I3DERR_FILECORRUPTED;
                    *pf = NULL;
                    (*pt)->DeleteFromTarget(NULL);
                } else if (!index) {
                    (*pt)->DeleteFromTarget(NULL);
                } else {
                    *pf = LoadFramy[index - 1];
                    LoadFramy[index - 1]->m_FrmFlags |= FRMFLAGS_TARGET;
                    pf++;
                }
            }
        }
    }
    dtaClose(LoadImageHandle);
    LoadImageHandle = -1;
    for (i = 0; i < LoadMaterialu; i++)
        LoadMaterialy[i]->Release();
    return ImageErrFlg;
}

#ifdef __APPLE__
// The box of a face group's triangles, in its mesh's space
static I3D_bbox GroupBox(I3D_face_group *fg, const I3D_vertex *verts)
{
    I3D_triface *faces = fg->GetFaces();
    I3D_bbox box;
    box.min = box.max = verts[faces[0][0]].pos;
    for (int i = 0; i < fg->num_faces; i++) {
        for (int k = 0; k < 3; k++)
            box.Absorb(verts[faces[i][k]].pos);
    }
    fg->UnlockFaces();
    return box;
}

static bool HasHoles(const I3D_face_group *fg)
{
    return fg->num_faces && fg->material && fg->material->flags & MATF_CKEY_ALPHA;
}

// The face group of the level that lies behind its windows with holes but ends below the upper ones: it has the
// windows' outline and starts at their height
static I3D_face_group *FindShortInside(I3D_mesh_level *level)
{
    const float near_enough = 0.5f, short_by = 5.0f;
    const I3D_vertex *verts = NULL;
    for (I3D_face_group *holes = level->fgroups; holes; holes = holes->next) {
        if (!HasHoles(holes))
            continue;
        if (!verts)
            verts = level->LockVertices(0);
        const I3D_bbox out = GroupBox(holes, verts);
        if (out.max.y - out.min.y < 4.0f * short_by)
            continue;
        for (I3D_face_group *fg = level->fgroups; fg; fg = fg->next) {
            if (!fg->num_faces || !fg->material ||
                    fg->material->flags & (MATF_CKEY_ALPHA | MATF_TXT_ALPHA | MATF_ADD_MODE))
                continue;
            const I3D_bbox in = GroupBox(fg, verts);
            if (fabsf(in.min.x - out.min.x) < near_enough && fabsf(in.min.y - out.min.y) < near_enough &&
                    fabsf(in.min.z - out.min.z) < near_enough && fabsf(in.max.x - out.max.x) < near_enough &&
                    fabsf(in.max.z - out.max.z) < near_enough && in.max.y < out.max.y - short_by)
                return fg;
        }
    }
    return NULL;
}

// The tall buildings have windows with holes and, right behind them, a surface with what is seen in them: the clouds'
// reflection by day, in the walls' own mesh, dark and lit rooms by night, in an object of its own named "pavouk". One
// tower's ends below its upper, narrower part, whose windows then show the sky. The window panels above such a surface
// are added to it, a little further in.
static void CoverWindows(I3D_mesh_level *inside)
{
    const I3D_frame *frm = LoadFramy[LoadFrameIndex];
    if (!inside->num_vertices || !inside->fgroups)
        return;
    const bool apart = frm->m_pName && !strcmp(frm->m_pName, "pavouk");
    I3D_face_group *target = apart ? inside->fgroups : FindShortInside(inside);
    if (!target || !target->num_faces)
        return;
    const float depth = 0.15f, wider = 1.15f;
    // The surface's texture coordinates from the windows', as they are to each other in the tower's lower part
    const float inside_u = -0.223f, inside_v = -0.1165f;
    const float top = GroupBox(target, inside->LockVertices(0)).max.y;
    std::vector<I3D_vertex> added;
    for (int i = apart ? 0 : LoadFrameIndex; i <= LoadFrameIndex; i++) {
        I3D_frame *f = LoadFramy[i];
        I3D_mesh_level *level = inside;
        if (f != frm) {
            if (f->GetType() != FRAME_VISUAL || ((I3D_visual *)f)->GetVisualType() != I3D_VISUAL_OBJECT)
                continue;
            I3D_mesh_object *mesh = ((I3D_object *)f)->GetMesh();
            level = mesh ? mesh->levels[0] : NULL;
        }
        if (!level || !level->num_vertices)
            continue;
        const S_vector offset = f->m_LocalMatrix(3) - frm->m_LocalMatrix(3);
        const I3D_vertex *verts = level->LockVertices(0);
        for (I3D_face_group *fg = level->fgroups; fg; fg = fg->next) {
            if (!HasHoles(fg))
                continue;
            I3D_triface *faces = fg->GetFaces();
            for (int j = 0; j < fg->num_faces; j++) {
                I3D_vertex v[3];
                bool above = true;
                for (int k = 0; k < 3; k++) {
                    v[k] = verts[faces[j][k]];
                    v[k].pos = v[k].pos + offset - v[k].normal * depth;
                    v[k].tex.u = 1.0f + v[k].tex.u * inside_u;
                    v[k].tex.v = (v[k].tex.v - 1.0f) * inside_v;
                    above = above && v[k].pos.y > top;
                }
                if (!above)
                    continue;
                // A little wider than the panel, behind the wall, so that nothing shows past its ends from the side
                const float x = (std::min({v[0].pos.x, v[1].pos.x, v[2].pos.x}) +
                    std::max({v[0].pos.x, v[1].pos.x, v[2].pos.x})) * 0.5f;
                const float z = (std::min({v[0].pos.z, v[1].pos.z, v[2].pos.z}) +
                    std::max({v[0].pos.z, v[1].pos.z, v[2].pos.z})) * 0.5f;
                const float u = (std::min({v[0].tex.u, v[1].tex.u, v[2].tex.u}) +
                    std::max({v[0].tex.u, v[1].tex.u, v[2].tex.u})) * 0.5f;
                for (int k = 0; k < 3; k++) {
                    v[k].pos.x = x + (v[k].pos.x - x) * wider;
                    v[k].pos.z = z + (v[k].pos.z - z) * wider;
                    v[k].tex.u = u + (v[k].tex.u - u) * wider;
                }
                added.insert(added.end(), v, v + 3);
            }
            fg->UnlockFaces();
        }
    }
    if (added.empty())
        return;
    const int num = inside->num_vertices;
    const I3D_vertex *v = inside->LockVertices(0);
    std::vector<I3D_vertex> verts(v, v + num);
    verts.insert(verts.end(), added.begin(), added.end());
    const I3D_triface *t = target->GetFaces();
    std::vector<I3D_triface> faces(t, t + target->num_faces);
    target->UnlockFaces();
    for (int i = 0; i < (int)added.size(); i += 3) {
        I3D_triface face;
        for (int k = 0; k < 3; k++)
            face[k] = (ushort)(num + i + k);
        faces.push_back(face);
    }
    inside->SetVertexMesh(verts.data(), (int)verts.size());
    target->SetFaces(faces.data(), (int)faces.size());
}
#endif

// An object's mesh from the file: a reference to an earlier object's (the frame's index), or its levels, each with its
// distance, vertices (or LEVEL_UVS_ONLY) and face groups. Errors set
// ImageErrFlg and return NULL; a bad material ends the level's face groups.
// FUNCTION: LS3DF 0x10061120
// FUNCTION: LS3DF11 0x1005e400
I3D_mesh_object *LoadMeshImage()
{
    int index = 0;
    dtaRead(LoadImageHandle, &index, 2);
    if (index) {
        I3D_mesh_object *mesh = ((I3D_object *)LoadFramy[index - 1])->GetMesh();
        mesh->AddRef();
        return mesh;
    }
    int num_lods = 0;
    dtaRead(LoadImageHandle, &num_lods, 1);
    if (!num_lods)
        return NULL;
    I3D_mesh_object *mesh = pI3DDriver->CreateMesh();
    if (!mesh) {
        dbgPrintf("!! Mesh not created  LoadMeshImage()  %s", ImageFileName);
        ImageErrFlg = I3DERR_OUTOFMEM;
        return NULL;
    }
    for (int i = 0; i < num_lods; i++) {
        I3D_mesh_level *level = pI3DDriver->CreateMeshLevel();
        if (!level) {
            dbgPrintf("!! Mesh_level not created  LoadMeshImage()  %s", ImageFileName);
            ImageErrFlg = I3DERR_OUTOFMEM;
            return NULL;
        }
        dtaRead(LoadImageHandle, &level->lod_dist, 4);
        int num_vertices = 0;
        dtaRead(LoadImageHandle, &num_vertices, 2);
        if (num_vertices == LEVEL_UVS_ONLY) {
            // An older level's m_pUV, which the PC's level has its vertex buffer's pointer in place of
            num_vertices = mesh->levels[0]->num_vertices;
            level->vb.buffer = (C_VBuffer *)new I3D_text_coor[num_vertices];
            if (!level->vb.buffer) {
                dbgPrintf("!! m_pUV not created  LoadMeshImage()  %s", ImageFileName);
                ImageErrFlg = I3DERR_OUTOFMEM;
                return NULL;
            }
            dtaRead(LoadImageHandle, level->vb.buffer, num_vertices * sizeof(I3D_text_coor));
        } else if (num_vertices) {
            I3D_vertex *verts = level->CreateVertexMesh(num_vertices);
            dtaRead(LoadImageHandle, verts, num_vertices * sizeof(I3D_vertex));
            level->UpdateBBox();
        }
        int num_fgroups = 0;
        dtaRead(LoadImageHandle, &num_fgroups, 1);
        while (num_fgroups--) {
            I3D_face_group *fg = pI3DDriver->CreateFaceGroup();
            if (!fg) {
                dbgPrintf("!! Face_group not created  LoadMeshImage()  %s", ImageFileName);
                ImageErrFlg = I3DERR_OUTOFMEM;
                return NULL;
            }
            int num_faces = 0;
            dtaRead(LoadImageHandle, &num_faces, 2);
            if (num_faces) {
                I3D_triface *faces = fg->CreateFaces(num_faces);
                if (!faces) {
                    dbgPrintf("!! Faces not created  LoadMeshImage()  %s", ImageFileName);
                    ImageErrFlg = I3DERR_OUTOFMEM;
                    return NULL;
                }
                dtaRead(LoadImageHandle, faces, num_faces * sizeof(I3D_triface));
            }
            int mat = 0;
            dtaRead(LoadImageHandle, &mat, 2);
            if (mat) {
                if (mat > LoadMaterialu) {
                    dbgPrintf("!! Invalid material ID:%d  materialu:%d  LoadImage() %s", mat, LoadMaterialu,
                        ImageFileName);
                    ImageErrFlg = I3DERR_FILECORRUPTED;
                    break;
                }
                fg->SetMaterial(LoadMaterialy[mat - 1]);
            }
            level->AddFGroup(fg, true);
        }
#ifdef __APPLE__
        CoverWindows(level);
#endif
        mesh->SetLOD(level, i);
        level->Release();
    }
    return mesh;
}

// Loads a .6ds file into a shadow's geometry: the vertices, the faces' indices, then each part's counts and the name of
// its frame (PC only, the name is its message's). With a time the file's timestamp has to be that one.
// FUNCTION: LS3DF 0x10061450
// FUNCTION: LS3DF11 0x1005e730
LS3D_RESULT LoadShadowImage(ShadowDef *def, const char *file_name, const FILETIME *time)
{
    if (!file_name || !*file_name)
        return I3DERR_INVALIDPARAMS;
    LoadImageHandle = dtaOpen(file_name, false);
    if (LoadImageHandle < 0)
        return I3DERR_NOFILE;
    char id[4];
    id[0] = 0;
    dtaRead(LoadImageHandle, id, 4);
    if (strcmp(id, "6DS")) {
        dtaClose(LoadImageHandle);
        return I3DERR_FILECORRUPTED;
    }
    int version = 0;
    dtaRead(LoadImageHandle, &version, 2);
    if (version != I3D_6DS_VERSION) {
        dtaClose(LoadImageHandle);
        return I3DERR_BADVERSION;
    }
    FILETIME ft;
    dtaRead(LoadImageHandle, &ft, sizeof(ft));
    if (time && CompareFileTime(time, &ft)) {
        dtaClose(LoadImageHandle);
        return I3DERR_BADTIMESTAMP;
    }
    dtaRead(LoadImageHandle, &ShadowInfo, sizeof(ShadowInfo));
    if (ShadowInfo.num_verts) {
        def->verts.reserve(ShadowInfo.num_verts);
        dtaRead(LoadImageHandle, def->verts.begin(), ShadowInfo.num_verts * sizeof(S_vector));
        def->verts.used_size = ShadowInfo.num_verts;
    }
    if (ShadowInfo.num_indices) {
        def->faces.reserve(ShadowInfo.num_indices);
        dtaRead(LoadImageHandle, def->faces.begin(), ShadowInfo.num_indices * sizeof(ushort));
        def->faces.used_size = ShadowInfo.num_indices;
    }
    if (ShadowInfo.num_parts) {
        def->parts.reserve(ShadowInfo.num_parts);
        def->parts.used_size = ShadowInfo.num_parts;
        SHADOWOBJDEF *part = def->parts.begin();
        while (ShadowInfo.num_parts--) {
            // num_verts and num_faces
            dtaRead(LoadImageHandle, &part->num_verts, 8);
            int len = 0;
            dtaRead(LoadImageHandle, &len, 1);
            part->name = new char[len + 1];
            if (!part->name) {
                dbgPrintf("!! Out of memory  LoadShadowImage()  %s", file_name);
                ErrorHandler(I3DERR_OUTOFMEM, ERR_FATAL, NULL);
                return I3DERR_OUTOFMEM;
            }
            if (len)
                dtaRead(LoadImageHandle, part->name, len);
            part->name[len] = 0;
            part++;
        }
    }
    dtaClose(LoadImageHandle);
    LoadImageHandle = -1;
    return I3D_OK;
}
