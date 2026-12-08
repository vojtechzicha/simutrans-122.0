"""RÚIAN layers analyze.py needs beyond administrative-maps: python3 fetch.py DIR"""
import json,os,sys,time,urllib.request,urllib.parse
DIR=sys.argv[1] if len(sys.argv)>1 else 'ruian'
os.makedirs(DIR,exist_ok=True)
S="https://ags.cuzk.gov.cz/arcgis/rest/services/RUIAN/Prohlizeci_sluzba_nad_daty_RUIAN/MapServer"
def req(layer,params):
    body=urllib.parse.urlencode({'f':'geojson','outSR':'5514',**params}).encode()
    for a in range(6):
        try:
            with urllib.request.urlopen(urllib.request.Request(f"{S}/{layer}/query",data=body),timeout=120) as r: return json.load(r)
        except Exception as e: print(layer,e,file=sys.stderr); time.sleep(2*(a+1))
    raise SystemExit(1)
def fetch(layer,name,fields,geom=True,page=200,off=20):
    ids=sorted(req(layer,{'where':'1=1','returnIdsOnly':'true','f':'json'})['objectIds'])
    feats=[]
    for i in range(0,len(ids),page):
        p={'objectIds':','.join(map(str,ids[i:i+page])),'outFields':fields,'returnGeometry':str(geom).lower()}
        if geom: p['maxAllowableOffset']=str(off)
        feats+=req(layer,p)['features']
    json.dump({'type':'FeatureCollection','features':feats},open(f'{DIR}/{name}.geojson','w'))
    print(name,len(feats),file=sys.stderr)
fetch(10,'praha-so','kod,nazev,obec')
fetch(8,'momc','kod,nazev,obec,spravniobvod')
fetch(13,'pou','kod,nazev,spravniobeckod,orp',geom=False,page=1000)
fetch(7,'ku','kod,nazev,obec',page=500)
