"""Generate the local DSON library using Blender geometry and the original maps."""
from pathlib import Path
import json,re,os,shutil,datetime
home=Path(__file__).resolve().parent
root=home/'Library'
src=home/'Tasha (Ace Combat 8) 2.0'/'textures'
bones,verts,uv,extras,polys,mats,weights,pg=json.loads((home/'mesh.json').read_bytes())
def table(v):return {'count':len(v),'values':v}
def write(uri,kind,**data):
    info={'id':uri,'type':kind,'contributor':{'author':'DAZ Quick'},'revision':'1.0','modified':datetime.datetime.now(datetime.timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')}
    p=root/uri[1:];p.parent.mkdir(parents=True,exist_ok=True)
    tmp=p.with_suffix('.tmp');tmp.write_text(json.dumps({'file_version':'0.6.1.0','asset_info':info,**data},separators=(',',':')),encoding='ascii');os.replace(tmp,p)
def channels(key,v=(0,0,0),suffix=False,**kw):
    return [dict(id=a,type='float',name=(a+key if suffix else a.upper()+key),label=a.upper()+' '+key,value=val,**kw) for a,val in zip('xyz',v)]
def label(name):
    return name.replace('l_','Left ').replace('r_','Right ').replace('upperarm','upper arm').replace('spine','spine ').replace('neck','neck ').title()
dsf='/data/QuickStudio/Tasha/Tasha.dsf'
uv_path='/data/QuickStudio/Tasha/UV/Default.dsf'
uv_url=uv_path+'#Default'
n=len(verts)
write(uv_path,'uv_set',uv_set_library=[dict(id='Default',name='Default',label='Default',vertex_count=n,uvs=table(uv),polygon_vertex_indices=extras)],scene=dict(uvs=[dict(id='Default-1',url='#Default')]))
nodes=[];instances=[]
for name,(p,a,b) in [('Tasha',[None,[0,0,0],[0,170,0]]),*bones.items()]:
    kind='bone' if p else 'figure'
    node=dict(id=name,name=name,type=kind,label=label(name),rotation_order='XYZ',inherits_scale=not p)
    ob=dict(id=name,url=dsf+'#'+name,name=name,label=label(name))
    if p: node['parent']=ob['parent']='#'+p
    for k,q,tag in [('center_point',a,'Origin'),('end_point',b,'End'),('orientation',[0,0,0],'Orientation')]:
        node[k]=channels(tag,q,True,visible=False,min=-10000,max=10000,step_size=.01)
    node.update(rotation=channels('Rotate',min=-180,max=180,step_size=.5),translation=channels('Translate',visible=not p,locked=bool(p and name!='hip'),min=-10000,max=10000,step_size=.1),scale=channels('Scale',[1]*3,visible=not p,min=-10000,max=10000,step_size=.005,display_as_percent=True),general_scale=dict(id='general_scale',type='float',name='Scale',label='Scale',value=1,min=.001,max=10000,display_as_percent=True,step_size=.005))
    if not p:ob['geometries']=[dict(id='TashaShape',url=dsf+'#TashaShape',label='Tasha',name='TashaShape',type='polygon_mesh')]
    nodes.append(node);instances.append(ob)
materials=[];applied=[];images={}
mapping={
'Nails':('Tasha Nails D2.png',None),
'Legs':('Tasha Legs D2.png',None),
'Mouth Cavity':('Tasha Head D2.png',None),
'Arms':('Tasha Arms D2.png',None),
'Head':('Tasha Head D2.png',None),
'Body':('Tasha Body D2.png',None),
'Genitals':('Tasha Body D2.png',None),
'Eyelashes':(None,'Lashes_TX_Sweet_Luisa9_O.jpg'),
'Eyes':('EyesD.png',None),
'Mouth':('G9F-MOUTH-DIF.jpg',None),
'Teeth':('G9F-MOUTH-DIF.jpg',None),
'Eyebrows_Primary-1.001':('AlbedoVariation02_Medium_Thin.jpg','OpacityCutout01_Thin.jpg'),
'Eyebrows_Secondary-1.001':('AlbedoVariation02_Medium_Thin.jpg','OpacityCutout01_Thin.jpg'),
'MI_NC003_Cloth01_02':('T_NC003_Cloth01_01_C.png',None),
'MI_NC001_Patch01':('T_NC001_Cloth01_Patch01_C.png',None),
'MI_NC003_Acce01_01':('T_NC003_Cloth01_02_C.png',None),
'MI_NC003_Acce01_01.001':('T_NC003_Cloth01_02_C.png',None),
'Hair':('T_NC003_Hair01_C.png','T_NC003_Hair01_Alpha.png')}
def texture(name):
    clean=name.replace(' ','_')
    url='/Runtime/Textures/QuickStudio/Tasha/'+clean
    dest=root/url[1:];dest.parent.mkdir(exist_ok=True,parents=True)
    if not dest.exists():shutil.copyfile(src/name,dest)
    images[url]=dict(id=clean+'-1',name=clean,map_gamma=0,map=[dict(url=url,label=clean)])
    return url
matgroups=[]
for i,m in enumerate(mats):
    mid='Tasha_'+re.sub('[^a-zA-Z0-9_]','_',m)
    matgroups.append(mid)
    color,alpha=mapping[m]
    rgb=[1,1,1] if color else [.08,.05,.03]
    lib_ch=dict(id='diffuse',name='Diffuse Color',type='float_color',value=[.7529412]*3,current_value=rgb)
    ch=lib_ch.copy()
    lib_ch.update(label='Base Color',min=0,max=1,clamped=True,step_size=1,default_image_gamma=0,mappable=True)
    if color:ch['image_file']=texture(color)
    iray=dict(type='studio/material/uber_iray',version='1.1.0.0')
    extras_m=[iray]
    channels_m=[dict(channel=dict(id='Glossy Roughness',type='float',current_value=.32 if m=='Eyes' else .58)),dict(channel=dict(id='Glossy Layered Weight',type='float',current_value=.42 if m=='Eyes' else .18))]
    if alpha: channels_m.append(dict(channel=dict(id='Cutout Opacity',type='float',current_value=1,image_file=texture(alpha))))
    extras_m.append(dict(type='studio_material_channels',channels=channels_m))
    materials.append(dict(id=mid,diffuse=dict(channel=lib_ch,group='/Base/Diffuse/Reflection'),extra=[iray]))
    applied.append(dict(id=mid+'-1',url='#'+mid,geometry='#TashaShape',groups=[mid],diffuse=dict(channel=ch),uv_set=uv_url,extra=extras_m))
geo=dict(id='TashaShape',name='TashaShape',type='polygon_mesh',vertices=table(verts),polygon_groups=table(pg),polygon_material_groups=table(matgroups),polylist=table(polys),default_uv_set=uv_url)
joints=[dict(id=k,node='#'+k,node_weights=table(w)) for k,w in weights.items()]
skin=dict(node='#Tasha',geometry='#TashaShape',vertex_count=n,joints=joints,selection_map=[dict(id='Tasha_selMap',mappings=[[k,k] for k in pg])])
mods=[dict(id='SkinBinding',name='SkinBinding',parent='#TashaShape',skin=skin,extra=[dict(type='skin_settings',auto_normalize_general=True,auto_normalize_local=True,auto_normalize_scale=True,binding_mode='General',general_map_mode='DualQuat',scale_mode='BindingMaps')])]
write(dsf,'figure',geometry_library=[geo],node_library=nodes,modifier_library=mods)
scene=dict(nodes=instances,modifiers=[dict(id='SkinBinding',url=dsf+'#SkinBinding',parent='#Tasha')],materials=applied)
write('/Tasha.duf','character',image_library=list(images.values()),material_library=materials,scene=scene)
print('Ready:', root/'Tasha.duf', len(nodes)-1,'bones',n,'vertices',len(polys),'faces',len(images),'maps')
