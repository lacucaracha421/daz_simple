import json,math,collections
from pathlib import Path
r=Path(__file__).parent/'Library'
d=json.loads((r/'Tasha.duf').read_bytes());a=json.loads((r/'data/QuickStudio/Tasha/Tasha.dsf').read_bytes()); u=json.loads((r/'data/QuickStudio/Tasha/UV/Default.dsf').read_bytes())['uv_set_library'][0]
g=a['geometry_library'][0];n=g['vertices']['count'];v=g['vertices']['values'];f=g['polylist']['values']; mats=g['polygon_material_groups']['values']
assert len(v)==n==u['vertex_count']
assert set(range(n))==set(j for p in f for j in p[2:])
sm=[0]*n
for b in a['modifier_library'][0]['skin']['joints']:
    assert b['id'] in {x['name'] for x in a['node_library']}
    for i,w in b['node_weights']['values']:sm[i]+=w
assert max(abs(x-1) for x in sm)<1e-5
assert all((r/m['map'][0]['url'][1:]).is_file() for m in d['image_library'])
assert len(set(mats))==len(mats)
for idx,vi,ui in u['polygon_vertex_indices']:
    assert vi in f[idx][2:] and ui<len(u['uvs']['values'])
print('Valid UV overrides',len(u['polygon_vertex_indices']),len(u['uvs']['values']),'Max weight error',max(abs(x-1) for x in sm))
vp=[set() for m in mats]
for p in f: vp[p[1]].update(p[2:])
for m,idxs in zip(mats,vp):
    print(m, len(idxs),[(round(min(coords),2),round(max(coords),2)) for coords in zip(*(v[i]+u['uvs']['values'][i] for i in idxs))])
