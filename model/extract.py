"""Run inside Blender with the supplied Tasha .blend open, autoexec disabled."""
import bpy
from pathlib import Path
import json,math,sys
from collections import defaultdict
root=Path(__file__).resolve().parent
def xyz(v): return [round(100*v.x,5),round(100*v.z+2.24,5),round(-100*v.y,5)]
arm=bpy.data.objects['Tasha Armature']
bones={}
groups={}
def add(name,parent,b,other=()):
    bb=arm.data.bones[b]
    bones[name]=[parent,xyz(bb.head_local),xyz(bb.tail_local)]
    for k in [b,*other]:groups[k]=name
add('hip','Tasha','hip')
add('pelvis','hip','pelvis')
add('spine1','hip','DEF-spine')
add('spine2','spine1','DEF-spine-1')
add('spine3','spine2','DEF-chest')
add('spine4','spine3','DEF-chest-1')
add('neck1','spine4','neck')
add('neck2','neck1','neck-1')
add('head','neck2','head')
bones['head'][2][1]=165
add('lowerjaw','head','lowerjaw',['lowerteeth']+['tongue0'+str(i) for i in range(1,6)])
for side in ['l_','r_']:
    s='.'+side[0].upper()
    add(side+'eye','head','eye'+s)
    add(side+'shoulder','spine4','clavicle'+s)
    for k,p,b in [('upperarm','shoulder','upper_arm'),('forearm','upperarm','forearm'),('thigh','','thigh'),('shin','thigh','shin')]:
        add(side+k,side+p if p else 'pelvis',b+s,[b+'.bend'+s,b+'.twist'+s])
    add(side+'foot',side+'shin','foot'+s,['tarsal'+s])
    add(side+'toes',side+'foot','toe'+s)
    add(side+'hand',side+'forearm','hand0'+s,['hand'+s])
    for f in ['thumb','index','middle','ring','pinky']:
        par=side+'hand'
        for i in range(1,4):
            name=side+f+str(i)
            add(name,par,('' if f=='thumb' else 'f_')+f+'.0'+str(i)+s)
            par=name
for bone in arm.data.bones:
    b=bone
    while b and b.name not in groups: b=b.parent
    if b:groups[bone.name]=groups[b.name]
verts=[]; uv=[]; extras=[]; extra=[]; polys=[]; matlist=[]; weights=defaultdict(list); poly_groups=list(bones.keys())
rigid={'Tasha Necklace Mesh':'spine4','Hair Mesh':'head','Genesis 9 Eyelashes Mesh':'head','G9 Eyebrows Card Style 02 Mesh':'head'}
for ob in bpy.context.scene.objects:
    if not (ob.type=='MESH' and ob.visible_get()) or ob.name=='Genesis 9 Tear Mesh':continue
    me=ob.data
    print('EXTRACT',ob.name, flush=True)
    fallback=rigid.get(ob.name)
    vgn=[groups.get(g.name) for g in ob.vertex_groups]
    thisverts={}; thisuv={}; primary={}
    uvdata=me.uv_layers.active.data
    for poly in me.polygons:
        ma=me.materials[poly.material_index].name
        if ma in ('EyeMoisture','Genitals'):continue
        if ob.name=='Tasha G9 Mesh':
            z=poly.center.z
            # Retain both shins behind the asymmetric rolled-up trouser cuffs.
            # Exclude feet inside shoes and all skin beneath the trousers.
            if z<.06 or .39<z<.80 or (.39<z<.995 and abs(poly.center.x)<.25):continue
        if ma not in matlist:matlist.append(ma)
        p=[];part=defaultdict(float)
        loops=list(poly.loop_indices)
        ux=math.floor(sum(uvdata[j].uv.x for j in loops)/len(loops)) if ob.name=='Tasha G9 Mesh' else 0
        for j in loops:
            vi=me.loops[j].vertex_index
            v=me.vertices[vi]
            u,t=uvdata[j].uv
            tc=(round(u-ux,7),round(t,7))
            if vi not in thisverts:
                w=defaultdict(float)
                if fallback: w[fallback]=1.
                else:
                    for g in v.groups:
                        name=vgn[g.group]
                        if name and g.weight>0.0002:w[name]+=g.weight
                if not w: w['head' if v.co.z>1.4 else 'pelvis']=1.
                thisverts[vi]=idx=len(verts)
                verts.append(xyz(ob.matrix_world@v.co));uv.append(tc)
                primary[vi]=max(w,key=w.get)
                tot=sum(w.values())
                for k,vv in w.items():weights[k].append([idx,round(vv/tot,7)])
            idx=thisverts[vi]
            if uv[idx]!=tc:
                key=(idx,tc)
                if key not in thisuv:
                    thisuv[key]=len(extra)
                    extra.append(tc)
                extras.append([len(polys),idx,thisuv[key]])
            part[primary[vi]]+=1
            p.append(idx)
        polys.append([poly_groups.index(max(part,key=part.get)),matlist.index(ma),*p])
for x in extras:x[2]+=len(verts)
print('DATA',len(verts),len(polys),matlist,flush=True)
print('WEIGHTS',[(k,len(v)) for k,v in weights.items()],flush=True)
(root/'mesh.json').write_text(json.dumps([bones,verts,uv+extra,extras,polys,matlist,weights,poly_groups],separators=(',',':')))
