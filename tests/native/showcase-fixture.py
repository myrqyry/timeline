#!/usr/bin/env python3
"""Create a fresh, offline show demo with synthetic source artwork."""
import json, sys, uuid
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

cfg, assets = map(Path, sys.argv[1:3])
theme = sys.argv[3]
def uid(name):
    return str(uuid.uuid5(uuid.NAMESPACE_URL, 'timeline-showcase:'+name))
def dump(path, obj):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(obj, indent=2)+'\n')
def base(name, kind, settings):
    return dict(name=name, uuid=uid(name), id=kind, versioned_id=kind, enabled=True,
                volume=1.0, balance=.5, mixers=0, settings=settings)
names=['Starting soon','Live studio','Intermission','Good night']
sources=[]
font='/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf'
for i,(name,accent,subtitle) in enumerate(zip(names,['#B9E7AE','#91C5D7','#E7C58E','#D3B5DF'],
        ['A SHOW ABOUT MAKING THINGS','TODAY / BUILD SOMETHING','BACK IN A MOMENT','THANKS FOR HANGING OUT'])):
    im=Image.new('RGB',(960,540),'#14221f'); d=ImageDraw.Draw(im)
    for j in range(12):
        x=570+j*31
        d.arc((x-260, -110+j*8, x+220, 620-j*14),30,275,fill=accent,width=2)
    d.rectangle((55,55,105,63),fill=accent)
    d.text((55,183), name.upper(), font=ImageFont.truetype(font,45),fill=accent)
    d.text((58,247),subtitle,font=ImageFont.truetype(font,17),fill='#e3e8db')
    file=f'card-{i}.png'; im.save(assets/file)
    sources.append(base(name+' card','image_source',dict(file='/mnt/'+file)))
    items=[dict(name=name+' card',source_uuid=uid(name+' card'),id=1,visible=True,pos=dict(x=0,y=0),scale=dict(x=2,y=2))]
    if name=='Live studio':
        items.append(dict(name='Accent panel',source_uuid=uid('Accent panel'),id=2,visible=True,pos=dict(x=100,y=840),scale=dict(x=1,y=1)))
    scene=base(name,'scene',dict(custom_size=False,items=items,id_counter=len(items)))
    scene['canvas_uuid']='6c69626f-6273-4c00-9d88-c5136d61696e'
    sources.append(scene)
sources.append(base('Accent panel','color_source_v3',dict(color=4287298745,width=340,height=60)))
def binding(key):
    return dict(sourceUuid=uid('Accent panel'),filterUuid='',key=key,type='int',domain='')
def cue(name, t, type, source, color, **kw):
    return dict(id=uid(name),time=t,type=type,source=source,label=name,showLabel=True,color=color,**kw)
ramp=dict(binding('width'), version=2,value=340,endValue=680,easing='ease-in-out')
events=[cue('Start',1000,0,'Starting soon','#9cd9a3'),
        cue('Go live',2500,0,'Live studio','#68c4c4'),
        cue('Expand accent',3200,14,'Accent panel','#dfaa70',hasDuration=True,duration=3200,data=json.dumps(ramp)),
        cue('Hold',7600,15,'','#90b7e0',data='1800'),
        cue('Break',9500,0,'Intermission','#d1abd9'),
        cue('Outro',12000,0,'Good night','#a9c894')]
doc=dict(schemaVersion=1,events=events,settings=dict(loop=False,endTime=15,snap=True,bpm=120,gridToBpm=False,showRecordButton=True,centerControls=True,zoomPixelsPerSecond=65))
bank=dict(version=1,active=0,timelines=[dict(name='Show rundown',document=doc),dict(name='Quick break',document=dict(schemaVersion=1,events=[cue('Break now',0,0,'Intermission','#d1abd9')],settings=dict(endTime=5)))])
rules=dict(version=3,rules=[dict(schema=2,id=uid('demo-rule'),enabled=False,cooldownMs=1000,
    trigger=dict(kind='hotkey',slot=1),condition=None,actions=dict(primary=dict(kind='counter',name='points',operation='add',amount=1)))])
collection=dict(name='Untitled',sources=sources,scene_order=[dict(name=n) for n in names],
    current_scene='Live studio',current_program_scene='Live studio',canvases=[],groups=[],current_transition='Fade',
    transition_duration=300,version=2,modules=dict(timeline_bank_v1=json.dumps(bank),timeline_chat_trigger_v1=json.dumps(rules)))
dump(cfg/'basic/scenes/Untitled.json',collection)
(cfg/'user.ini').write_text('[General]\nFirstRun=true\nConfirmOnExit=false\n[Appearance]\nTheme='+theme+'\nFontScale=10\nDensity=-2\n')
def action(name,scene,color):
    return dict(id=uid(name),label=name,type=0,source=scene,color=color)
def control(name,kind,key,**kw):
    return dict(id=uid(name),label=name,type=-1,control=kind,binding=binding(key),showValue=True,**kw)
grid=dict(id=uid('Scene grid'),label='Scenes',type=-1,control='button-grid',slots=[action('Intro',names[0],'#9cd9a3'),action('Live',names[1],'#68c4c4'),action('Break',names[2],'#d1abd9'),action('Outro',names[3],'#dfaa70')])
linked=control('Accent','linked-knob','width',links=[dict(binding=binding('height'),**{'from':0,'to':20},curve='linear')])
buttons=[grid,action('Live now',names[1],'#68c4c4'),control('Width','slider','width'),linked,
         control('Size XY','xy','width',bindingY=binding('height'),xySize=60),
         control('Wide / slim','state-toggle','width',toggleA=340,toggleB=680),
         dict(id=uid('Looks'),label='Looks',type=-1,control='morph-ab',target=linked['id'],duration=1500,easing='ease-in-out')]
dump(cfg/'plugin_config/timeline/macro_buttons.json',dict(version=2,activeStrip='main',strips=[
    dict(id='main',name='Live controls',orientation='horizontal',buttons=buttons),
    dict(id='breaks',name='Breaks',orientation='horizontal',buttons=[action('Back live',names[1],'#68c4c4')])],individualStrips=[]))
