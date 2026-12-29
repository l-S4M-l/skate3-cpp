#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Pack a district's original mission predicates/volumes for the C++ mission lab."""
import argparse
import re
import collections
import functools
import hashlib
import json
from pathlib import Path
import struct
import sys
sys.dont_write_bytecode = True
from lua_literals import calls


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--catalog',type=Path,default=Path('private/mission-data'))
    p.add_argument('--district',default='DIST_University')
    p.add_argument('--out',type=Path,default=Path('private/missions/University.s3mission'))
    # The Challenge Map lists every world's challenges: none of the original map_filter predicates tests the world (they test
    # ChallengeType / MapCategoryTags / DebugOnly), and a row in another world travels there. --all-worlds packs the challenges of
    # every world stream; the default keeps the single-district selection.
    p.add_argument('--all-worlds',action='store_true')
    a=p.parse_args();repo=Path(__file__).resolve().parents[2]
    assert a.out.resolve().is_relative_to(repo/'private')
    def read(path):return json.loads(path.read_text(encoding='utf-8'))
    missions_rows=read(a.catalog/'missions.json')
    for row in missions_rows:row['_root']=a.catalog
    if a.all_worlds:
        # The DLC packs' challenges (tools/dlc/export_dlc_missions.py: <catalog>/dlc/<package>/missions.json + details, Lua, local-data
        # string pools and trigger volumes in the base schema, paths relative to the package folder). Rows whose world stream ships in no
        # archive (the 22 Danny Way's Greatest Hits challenges of dist_dannywaydlc) are left out, as validation.json lists them.
        for bank in sorted((a.catalog/'dlc').glob('*/missions.json')):
            unreachable={i['id'] for i in read(bank.parent/'validation.json').get('issues',[]) if 'no base or DLC archive' in i.get('issue','')} if (bank.parent/'validation.json').is_file() else set()
            for row in read(bank):
                if row['id'] in unreachable:continue
                row['_root']=bank.parent;missions_rows.append(row)
    selected=[r for r in missions_rows if r['world_stream']==a.district or (a.all_worlds and r['world_stream']) or (r['world_stream'] and r['template']=='own_the_spots' and r['id']!='ots_ind_01') or (r['world_stream'] and r['template']=='tutorial') or (a.all_worlds and r['template']=='anywhere_photos')]
    # 2026-11-12: Anywhere photos (photo_anyw_*: Billboard / Ad photos, no world stream or location; retail starts them from the
    # Challenge Map wherever the player is and the photographer is placed from the LB quick menu) are packed with an empty district.
    # ==== worlds ==== the base db.big collections plus each DLC package's own db (tools/mission_data/export_dlc.py writes
    # <catalog>/dlc/<package>/). Fields are matched by id: the two exports name different subsets of them.
    collections_rows=[json.loads(line) for line in (a.catalog/'collections.jsonl').read_text(encoding='utf-8').splitlines()]
    locators=read(a.catalog/'locators.json');language=read(a.catalog/'localization-english.json')
    for row in collections_rows:row['package']=''
    dlc_root=a.catalog/'dlc'
    for bank in sorted(dlc_root.glob('*/collections.jsonl')):
        for line in bank.read_text(encoding='utf-8').splitlines():
            row=json.loads(line);row['package']=bank.parent.name;collections_rows.append(row)
        for key,value in read(bank.parent/'localization-english.json').items():language.setdefault(key,value)
        locators+=read(bank.parent/'locators.json')
    def localized(value,strict=True):
        if not value.startswith('ID_'):return value
        h=0xffffffff
        for c in value.encode('utf-8'):h=(h*33+c)&0xffffffff
        result=language.get(f'{h:08X}')
        if result is None and strict:raise ValueError('Unresolved map location text: '+value)
        return value if result is None else result
    def fid(row,key,default=None):
        for f in row['fields'].values():
            if f.get('field_id')==key:return f.get('value')
        return default
    WORLD_STREAM,RENDER_LOCATION,START_LOCATOR,IS_SKATE_PARK,ALLOW_IN_PARKS_TAB,WORLD_TITLE,PARK_FILE='2A655E8A29C1F642','7E23D10785C43717','3735C5C12E8E7AE1','0C54AD24155E3220','887AB7600B7FA9A0','095E1D9778F0C6F4','79B248E8469DC5DA'
    # A DLC world can be copied into several of its package's vaults (the Danny Way teleport local data): keep the first.
    world_rows={}
    for row in collections_rows:
        if row['class']=='world':world_rows.setdefault(row['key'],row)
    def world_field(row,key):
        seen=set()
        while row and row['key'] not in seen:
            seen.add(row['key']);value=fid(row,key)
            if value is not None:return value
            row=world_rows.get(row.get('parent_key'))
        return None
    def locator_matrix(stream,name):
        found=[v for v in locators if v['district'].lower()==stream.lower() and v['locator'].lower()==name.lower()]
        return found[0]['matrix'] if found else None
    worlds={}
    for row in world_rows.values():
        stream=world_field(row,WORLD_STREAM) or '';render=world_field(row,RENDER_LOCATION);start=world_field(row,START_LOCATOR) or ''
        title=world_field(row,WORLD_TITLE) or ''
        worlds[row['name'].lower()]={'world':row['name'],'package':row['package'],'stream':stream,'render_location':render.get('name','') if isinstance(render,dict) else '',
            'start_locator':start,'start':locator_matrix(stream,start) if stream and start else None,'skate_park':world_field(row,IS_SKATE_PARK) is True,
            'parks_tab':world_field(row,ALLOW_IN_PARKS_TAB) is True,'title':localized(title,strict=False) if title else '','park':world_field(row,PARK_FILE) or ''}  # some world titles (ID_WORLD_MALOOFMONEYCUP) have no English string
    # A world's start is the park start locator (world field 3735C5C12E8E7AE1, read for skate.Parks). A DLC world that is not a park has
    # none in use (Art Gallery's z_ArtGallery is a 0,0,0 dummy): its start is its own fe_locations row, the Challenge Map's entry to it.
    for w in worlds.values():
        if w['skate_park'] or not w['package']:continue
        w['start_locator'],w['start']='',None
        for row in collections_rows:
            target=fid(row,'7565CD2A80E93A5E') if row['class']=='fe_locations' else None
            if not isinstance(target,dict) or target.get('name','').lower()!=w['world'].lower():continue
            name=(fid(row,'61422BD0D7AC4BF6') or {}).get('locator','')
            if name and (matrix:=locator_matrix(w['stream'],name)):w['start_locator'],w['start']=name,matrix;break
    # private/missions/worlds.tsv: the deck viewer's world table (viewer/examples/world_directory.hpp).
    with (a.out.parent/'worlds.tsv').open('w',encoding='utf-8',newline='\n') as f:
        f.write('# world\tpackage\tstream\trender_location\tstart_locator\tskate_park\tparks_tab\ttitle\tstart matrix (16, row major) or -\tpark file\n')
        for w in sorted(worlds.values(),key=lambda w:(w['package'],w['world'])):
            m=' '.join(repr(float(v)) for r in w['start'] for v in r) if w['start'] else '-'
            f.write('\t'.join([w['world'],w['package'] or '-',w['stream'] or '-',w['render_location'] or '-',w['start_locator'] or '-',str(int(w['skate_park'])),str(int(w['parks_tab'])),w['title'] or '-',m,w['park'] or '-'])+'\n')
    @functools.lru_cache(maxsize=None)
    def triggers_index():return read(a.catalog/'triggers.json')+[v for bank in sorted((a.catalog/'dlc').glob('*/triggers.json')) for v in read(bank)]
    locator_file=a.catalog/'mission-locators.json'
    mission_locators=read(locator_file) if locator_file.is_file() else []
    spline_file=a.catalog/'mission-splines.json'
    mission_splines={(v['group'].casefold(),int(v['guid'],16)):v for v in (read(spline_file) if spline_file.is_file() else [])}
    ribbon_fields={}
    with (a.catalog/'collections.jsonl').open(encoding='utf-8') as entries:
        for line in entries:
            entry=json.loads(line)
            if entry['class'] in ('ribbon_indicator','ribbon_spline'):
                ribbon_fields[(entry['class'],entry['key'])]=entry['fields']
    out=bytearray(b'S3MIS022');provenance=[];stats=collections.Counter();warnings=[]
    def u32(n):out.extend(struct.pack('<I',n))
    def text(s):
        b=(s or '').encode('utf-8');u32(len(b));out.extend(b)
    def floats(values):out.extend(struct.pack('<'+'f'*len(values),*values))
    text(a.district);u32(len(selected))
    for row in selected:
        root=row['_root'];path=root/row['detail'];raw=path.read_bytes();d=json.loads(raw)
        provenance.append({'id':row['id'],'detail':path.relative_to(a.catalog).as_posix(),'sha256':hashlib.sha256(raw).hexdigest()})
        for field in ['id','title','description','template','world_stream']:text(row[field])
        local_data=next((v.get('fields',{}) for v in d.get('local_data',[]) if v.get('class')=='challenge_local_data'),{})
        follow_distance=local_data.get('FTLMaxFollowDistance',{}).get('value',-1.0)
        if not isinstance(follow_distance,(int,float)) or follow_distance<=0:follow_distance=-1.0
        floats([follow_distance])
        # Preserve authored challenge timing and FTL lifecycle data; absent fields use -1/false/empty,
        # so the runtime cannot silently substitute guessed retail values.
        for key in ['CountdownDelay','TeamIntroductionDelay','OutOfBoundsTime','TimeToWaitBeforeReplay']:
            value=local_data.get(key,{}).get('value',-1.0)
            if not isinstance(value,(int,float)) or value<0:value=-1.0
            floats([value])
        def local_bool(key):return int(local_data.get(key,{}).get('value') is True)
        for key in ['SpawnOffboard','ResetAILinesOnBail','ResetAILinesOnPlayerUseSessionMarker','ResetObjectivesOnPlayerUseSessionMarker']:
            u32(local_bool(key))
        for key in ['CentralMessageHALIDChallengeComplete','CentralMessageHALIDChallengeFailed','CentralMessageHALIDReturnToChallengeArea','CentralMessageHALIDTeamIndication',
                    'AudioPlayerRestartChallenge','AudioPlayerFailedChallenge','AudioPlayerQuitChallenge','AudioPlayerSucceedChallenge','AudioPlayerWonChallenge']:
            value=local_data.get(key,{}).get('value','')
            if not isinstance(value,str):value=''
            text(value)
        start=local_data.get('StartLocation',{}).get('value')
        name=start.get('locator') if isinstance(start,dict) else None
        start_records=[loc for loc in mission_locators if loc['group'].casefold()==row['id'].casefold() and loc['locator']==name]
        start_variants={}
        for loc in start_records:
            slots=tuple(tuple(value for column in matrix for value in column) for matrix in loc.get('spawn_matrices',[]))
            base=tuple(value for column in loc['matrix'] for value in column)
            start_variants[(base,slots)]=loc
        leader_start=None
        u32(len(start_variants)==1)
        if len(start_variants)==1:
            loc=next(iter(start_variants.values()))
            slots=loc.get('spawn_matrices',[])
            # the player stands on position slot 0, or on a locator without slots itself (RECOVERED GetSpawnLocation 82910EB0)
            player_matrix=slots[0] if slots else loc['matrix']
            floats([v for column in player_matrix for v in column]);stats['mission_local_starts']+=1
            if follow_distance>0 and len(slots)>1:
                leader_start=[v for column in slots[1] for v in column]
                stats['ftl_leader_starts']+=1
        elif follow_distance>0 and name:
            warnings.append({'id':row['id'],'issue':'Missing or ambiguous mission-local start','locator':name})
        endpoints=set()
        if follow_distance>0:
            for objective in d['objectives']:
                for indicator in objective['fields'].get('VisualIndicators',{}).get('value',[]):
                    raw=bytes.fromhex(indicator.get('raw_hex',''))
                    if len(raw)!=80 or int.from_bytes(raw[:4],'big')!=0 or raw[32:40].hex()!='3297556becb605e2':
                        continue
                    locator=indicator.get('locator')
                    if not locator:
                        continue
                    fields=ribbon_fields.get(('ribbon_indicator',raw[40:48].hex().upper()),{})
                    ref=fields.get('Hash_8D090C8B5931547A',{}).get('value',{})
                    spline=ribbon_fields.get(('ribbon_spline',ref.get('key')),{})
                    guid=spline.get('Hash_1AFE1B981FB92727',{}).get('value')
                    if not isinstance(guid,int) or not 0<guid<2**64:
                        continue
                    for loc in mission_locators:
                        if loc['group'].casefold()==row['id'].casefold() and loc['locator']==locator:
                            endpoints.add((guid,tuple(v for column in loc['matrix'] for v in column)))
        u32(len(endpoints)==1)
        if len(endpoints)==1:
            guid,matrix=next(iter(endpoints))
            out.extend(struct.pack('<Q',guid));floats(matrix);stats['mission_endpoints']+=1
        elif len(endpoints)>1:
            warnings.append({'id':row['id'],'issue':'Ambiguous endpoint indicator'})
        # S3MIS013 signup camera (attrib-hash names: SignupCameraEnabled / Location / Direction / FOV).
        gf=d['global_data']['fields']
        enabled=gf.get('Hash_A972EAEFC6C106B6',{}).get('value') is True
        cam_loc=gf.get('Hash_B4F74CB7A94FC13B',{}).get('value');cam_dir=gf.get('Hash_D94A3802549310F3',{}).get('value');cam_fov=gf.get('Hash_9BAF23F097645AB2',{}).get('value')
        has_camera=enabled and isinstance(cam_loc,list) and len(cam_loc)==3 and isinstance(cam_dir,list) and len(cam_dir)==3 and isinstance(cam_fov,(int,float)) and 0<cam_fov<180
        u32(has_camera)
        if has_camera:floats(list(cam_loc)+list(cam_dir)+[cam_fov]);stats['signup_cameras']+=1
        # Preserve the retail local-data FTLEndVolume reference. The final 8 bytes of its RW reference
        # are the authored trigger GUID used by the trigger export above.
        end_volume=local_data.get('FTLEndVolume',{}).get('value',{})
        raw_hex=end_volume.get('raw_hex','') if isinstance(end_volume,dict) else ''
        end_id=int.from_bytes(bytes.fromhex(raw_hex)[-8:],'big') if len(raw_hex)>=32 else 0
        matching_end=[v for v in d['triggers'] if int(v['id'],16)==end_id] if end_id else []
        has_end_volume=follow_distance>0 and len(matching_end)==1
        if follow_distance>0 and not has_end_volume:
            warnings.append({'id':row['id'],'issue':'FTLEndVolume reference did not resolve to exactly one exported trigger','raw_hex':raw_hex})
        u32(has_end_volume)
        if has_end_volume:out.extend(struct.pack('<Q',end_id));stats['ftl_end_volumes']+=1
        u32(leader_start is not None)
        if leader_start is not None:floats(leader_start)
        # S3MIS016: every objective's spline VisualIndicators (ribbon_indicator -> ribbon_spline GUID, the same retail
        # type as the FTL endpoint), e.g. the glowing grind spline in film_univ_05. Objective index, GUID, locator matrix.
        spline_indicators=[]
        # Index into the written objective list (challenge_objective records only; groups are not objectives).
        for index,objective in enumerate(v for v in d['objectives'] if v['class']=='challenge_objective'):
            for indicator in objective['fields'].get('VisualIndicators',{}).get('value',[]):
                raw=bytes.fromhex(indicator.get('raw_hex',''))
                if len(raw)==80 and int.from_bytes(raw[:4],'big')==1:
                    # Kind 1 (RECOVERED record location): an EB0021 spline in the challenge's own missions.big arena
                    # (GUID at bytes 16..24), world space; e.g. film_univ_05's second ledge 2C701707002600AB.
                    guid=int.from_bytes(raw[16:24],'big')
                    spline=mission_splines.get((row['id'].casefold(),guid))
                    if spline and spline['segments']:spline_indicators.append((index,1,guid,[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1],spline['segments']))
                    elif guid:warnings.append({'id':row['id'],'issue':'Kind-1 indicator spline not in mission-splines.json','guid':f'{guid:016X}'})
                    continue
                if len(raw)!=80 or int.from_bytes(raw[:4],'big')!=0 or raw[32:40].hex()!='3297556becb605e2':continue
                locator=indicator.get('locator')
                if not locator:continue
                fields=ribbon_fields.get(('ribbon_indicator',raw[40:48].hex().upper()),{})
                ref=fields.get('Hash_8D090C8B5931547A',{}).get('value',{})
                spline=ribbon_fields.get(('ribbon_spline',ref.get('key')),{})
                guid=spline.get('Hash_1AFE1B981FB92727',{}).get('value')
                if not isinstance(guid,int) or not 0<guid<2**64:continue
                for loc in mission_locators:
                    if loc['group'].casefold()==row['id'].casefold() and loc['locator']==locator:
                        spline_indicators.append((index,0,guid,[v for column in loc['matrix'] for v in column],[]));break
        u32(len(spline_indicators))
        for index,source,guid,matrix,segments in spline_indicators:
            u32(index);u32(source);out.extend(struct.pack('<Q',guid));floats(matrix)
            u32(len(segments))
            for segment in segments:floats([v for coefficient in segment for v in coefficient])
            stats['spline_indicators' if source==0 else 'arena_spline_indicators']+=1
        global_fields=d['global_data']['fields'];kind=global_fields.get('ChallengeType',{}).get('value',{}).get('u32_words',[0xffffffff])[0];u32(kind)
        tags=global_fields.get('MapCategoryTags',{}).get('value',[]);u32(len(tags))
        for tag in tags:text(tag)

        signup=(d.get('global_data') or {}).get('fields',{}).get('Hash_8022BA64CB8E431D',{}).get('value')
        # 82D54110..44 fetches this field and passes f1 to GenerateLocationActivityBBox.
        # 82BD2884..94 uses40 only when supplied extent is not positive.
        if not isinstance(signup,(int,float)):raise ValueError('Missing authored signup extent: '+row['id'])
        floats([signup if signup>0 else 40.0])
        # Own the Spot = ChallengeType 9 (every base own_the_spots row has it; DLC spots inherit their own banks' templates, e.g.
        # dlc_mmcn_own_the_spots, so the template name misses them).
        spot=kind==9;u32(spot)
        if spot:
            local=d['local_data'][0]['fields'];own=local['PointRequirement']['value'];kill=local['KilledItScore']['value']
            if not all(isinstance(v,(int,float)) and v>=0 for v in (own,kill)):raise ValueError('Invalid authored spot requirements')
            floats([own,kill]);stats['offline_spots']+=1

        # v9: a `teleports` challenge's exit. challenge_local_data TeleportExitLocation item (32 bytes): world RefSpec (class, key,
        # extra) then the exit locator name as an offset into the challenge's own local-data string pool (challenge_local_data/<id>.bin);
        # TeleporterTrigger (16 bytes): pool offset of "<stream>|<volume>|0x<id>", 0, then the trigger volume's instance id.
        teleport=None;volumes=list(d['triggers'])
        # S3MIS020: trigger volumes the objective / hint scripts name by GUID but the challenge record does not carry (they live in the
        # world's own stream: film_univ_09's tut_univ_01_spotvolume_* / target / error volumes, DIY Skate Park's spot / target volumes).
        # Joined by id from the export's trigger index, the same way the teleport entry volumes are.
        script_ids=set()
        for v in d['objectives']:
            src=((v['fields'].get('Hash_E13D9C326E4D98D5') or {}).get('value') or {})
            for m in re.finditer('["'+"'"+']([0-9]{17,20})["'+"'"+']',src.get('source','') if isinstance(src,dict) else ''):
                n=int(m.group(1))
                if n<2**64:script_ids.add('%016x'%n)
        have={v['id'].lower() for v in volumes}
        missing_ids=sorted(i for i in script_ids-have)
        if missing_ids:
            index={v['id'].lower():v for v in triggers_index()}
            for i in missing_ids:
                if i in index:volumes.append(index[i]);stats['script_volumes_joined']+=1
        local_fields=(d.get('local_data') or [{'fields':{}}])[0]['fields']
        exits=local_fields.get('TeleportExitLocation',{}).get('value') or []
        if exits:
            if len(exits)!=1:raise ValueError('Teleport with several exits: '+row['id'])
            heap=(root/'raw/db/data/db/challenge_local_data'/(row['id']+'.bin')).read_bytes()
            def pooled(pointer):return heap[pointer:heap.index(0,pointer)].decode('utf-8')
            _,key,_,pointer,_=struct.unpack('>QQQII',bytes.fromhex(exits[0]['raw_hex']))
            target=world_rows.get(f'{key:016X}');locator=pooled(pointer)
            if not target:raise ValueError('Teleport exit world unknown: '+row['id'])
            stream=worlds[target['name'].lower()]['stream'];matrix=locator_matrix(stream,locator) if stream else None
            if not matrix:raise ValueError('Teleport exit locator missing: '+row['id']+' '+locator)
            trigger=bytes.fromhex(local_fields['TeleporterTrigger']['value']['raw_hex']);volume_id=trigger[8:16].hex()
            if not any(v['id']==volume_id for v in volumes):
                # five entry volumes live in the world's own stream, not the mission stream; the export indexed them in triggers.json
                found=[v for v in triggers_index() if v['id']==volume_id]
                if len(found)!=1:raise ValueError('Teleport volume missing: '+row['id']+' '+volume_id)
                volumes.append(found[0])
            teleport={'world':target['name'],'stream':stream,'locator':locator,'matrix':matrix,'volume':volume_id};stats['teleports']+=1
        locations=[v for v in row['location_matches'] if v['district']==row['world_stream']]
        u32(len(locations)==1)
        if len(locations)==1:floats([v for column in locations[0]['matrix'] for v in column]);stats['start_locators']+=1
        elif locations:warnings.append({'id':row['id'],'issue':'Ambiguous start locator; no position selected.'})
        u32(len(volumes));stats['triggers']+=len(volumes)
        for volume in volumes:
            out.extend(struct.pack('<Q',int(volume['id'],16)));text(volume['name'])
            shape=volume.get('shape',{});supported=shape.get('kind')=='box' and volume.get('shape_matches_aabb') is True and shape.get('fatness',0)==0
            u32(supported)
            reason='' if supported else 'Shape missing, rounded/unsupported, or authored-AABB consistency warning; query disabled.'
            text(reason)
            if supported:
                floats(shape['center']+[v for axis in shape['axes'] for v in axis]+shape['half_extents']);stats['point_query_boxes']+=1
            else:
                stats['unsupported_volumes']+=1
                warnings.append({'id':row['id'],'volume_id':volume['id'],'volume':volume['name'],'issue':reason})
        objectives=[v for v in d['objectives'] if v['class']=='challenge_objective'];u32(len(objectives));stats['objectives']+=len(objectives)
        bykey={v['id'].split('/')[-1]:i for i,v in enumerate(objectives)}
        for objective in objectives:
            text(objective['id']);text(objective['name'])
            field=objective['fields'].get('Hash_E13D9C326E4D98D5',{})
            value=field.get('value',{});source=value.get('source','') if isinstance(value,dict) else ''
            label=value.get('localized_strings_at_offsets',{}).get('12','') if isinstance(value,dict) else ''
            if source:
                paths=[root/name for name in field.get('logic',[]) if name.startswith('logic/source/')]
                assert paths and any(path.read_bytes()==source.encode('utf-8') for path in paths),(row['id'],objective['id'],'source bytes differ')
                stats['verified_source_payloads']+=1
            text(label);text(source);text(field.get('source',''))
            stats['original_source_predicates']+=bool(source)
            # RECOVERED TU3 constructor rule: cChallengeObjective starts with HUD row type 1
            # (checkbox); Hash_2B245EC6D20A64AA > 1 changes it to 0 (fraction/value).
            # Preserve the authored raw Int16 decision per objective instead of inferring it
            # from mission family or ID. The hash's full semantic name is still unresolved.
            row_type=objective['fields'].get('Hash_2B245EC6D20A64AA',{}).get('value')
            if row_type is not None and (not isinstance(row_type,int) or isinstance(row_type,bool) or not 0<=row_type<=32767):
                raise ValueError('Invalid objective HUD row Int16: '+row['id']+'/'+objective['name'])
            checkbox_row=row_type is None or row_type<=1
            u32(checkbox_row)
            stats['hud_checkbox_rows' if checkbox_row else 'hud_fraction_rows']+=1
            # RECOVERED schema type: Hash_D7332063BE5CC0EB is eTriggerActivationMode.
            # Preserve presence separately from its raw value; mode 5 has sequence-begin/complete behavior.
            activation_field=objective['fields'].get('Hash_D7332063BE5CC0EB',{}).get('value')
            activation_mode=None
            if isinstance(activation_field,dict):
                words=activation_field.get('u32_words') or []
                if words:activation_mode=words[0]
                elif activation_field.get('raw_hex'):
                    raw=bytes.fromhex(activation_field['raw_hex'])
                    if len(raw)!=4:raise ValueError('Invalid objective activation-mode width: '+row['id']+'/'+objective['name'])
                    activation_mode=int.from_bytes(raw,'big')
            elif isinstance(activation_field,int) and not isinstance(activation_field,bool):activation_mode=activation_field
            if activation_mode is not None and not 0<=activation_mode<=0xffffffff:
                raise ValueError('Invalid objective activation mode: '+row['id']+'/'+objective['name'])
            u32(activation_mode is not None);u32(activation_mode or 0)
            stats['objectives_with_activation_mode']+=activation_mode is not None
            if activation_mode==5:stats['sequence_gated_objectives']+=1
        fields=(d.get('global_data') or {}).get('fields',{})
        groups={v['id'].split('/')[-1]:v for v in d['objectives'] if v['class']=='challenge_objectives_group'}

        def objective_groups(field):
            result=[]
            for ref in fields.get(field,{}).get('value') or []:
                group=groups.get(ref['key'])
                if not group:
                    warnings.append({'id':row['id'],'issue':field+' group unresolved','key':ref['key']});continue
                indices=[]
                members=group['fields'].get('Objectives',{}).get('value') or []
                for member in members:
                    key=member['key']
                    if key in bykey:indices.append(bykey[key])
                    else:warnings.append({'id':row['id'],'issue':field+' objective unresolved','key':key})
                # Do not admit an incomplete Kill It group with easier criteria.
                if field=='ObjectivesKilledIt' and len(indices)!=len(members):continue
                points=group['fields'].get('PointRequirement',{}).get('value') or 0
                if not isinstance(points,int) or isinstance(points,bool) or not 0<=points<=0xffffffff:
                    raise ValueError('Invalid group PointRequirement: '+group['id'])
                result.append((indices,points))
            return result

        owned=fields.get('ObjectivesOwned',{}).get('value') or []
        owned_groups=objective_groups('ObjectivesOwned')
        indices=[index for members,_ in owned_groups for index in members]
        killed_it_groups=objective_groups('ObjectivesKilledIt')
        if not owned and row['template']=='tutorial':
            # S3MIS020: the tutorials stategraph builds its group with Objectives.MakeObjectives (make_objectives/stateenter 13b8b85d), not
            # MakeObjectivesFromGroup('ObjectivesOwned'): a tutorial lists its objectives directly in challenge_global_data.Objectives
            # (tut_skpk_01..05). INFERRED: that list is the group the tutorial completes on.
            for ref2 in fields.get('Objectives',{}).get('value',[]) or []:
                if isinstance(ref2,dict) and ref2.get('key') in bykey:indices.append(bykey[ref2['key']]);stats['direct_objective_list_rows']+=1
        u32(len(indices))
        for i in indices:u32(i)
        u32(teleport is not None)
        if teleport:
            text(teleport['world']);text(teleport['stream']);text(teleport['locator']);floats([v for r in teleport['matrix'] for v in r])
            out.extend(struct.pack('<Q',int(teleport['volume'],16)))
        # S3MIS020 (career chain): the challenge's world collection (dist_startpark_progression: which park layout the
        # stream is entered as), challenges.ObjectiveFlow and each objective's DisplayInHUD, activation presentation events
        # and FailureObjectives callbacks.
        text(row.get('world') or '')
        # The challenge's missions.big asset group (data/content/missions/<group>/, its tDMOData props): INFERRED from the Location locator
        # name, <group>_challengelocator_NN (film_univ_09 -> tut_univ_01, whose objectives and volumes carry the same prefix).
        location_name=(fields.get('Location') or {}).get('value',{}).get('locator','') if isinstance((fields.get('Location') or {}).get('value'),dict) else ''
        group_match=re.match(r'(.+?)_challengelocator_\d+$',location_name or '',re.I)
        text(group_match.group(1).lower() if group_match else row['id'])
        # RECOVERED: challenges.ObjectiveFlow (attrib key CE53161A0E754F51, getter 82C5FEE0) = tObjectiveFlow {type, count}, handed to
        # cChallengeObjectivesManager::AddObjectiveChallenge 82C71270 and read by cChallengeObjectiveGroup::ActivateObjectives 82C6D168.
        flow=(fields.get('Hash_CE53161A0E754F51') or fields.get('ObjectiveFlow') or {}).get('value') or {}
        flow_words=flow.get('u32_words') if isinstance(flow,dict) else None
        if flow_words and len(flow_words)==2:u32(flow_words[0]);u32(flow_words[1]);stats['objective_flow_type_%d'%flow_words[0]]+=1
        else:u32(0);u32(1);stats['objective_flow_default']+=1
        bank_heaps={}
        def bank_string(record_id,word):
            # tChallengePresentationEvent arguments: 16 = no string; otherwise an offset into the record's vault string pool
            # (raw/db/<bank>.bin, the same pool the objective's source pointer indexes).
            if word==16:return ''
            bank=record_id.split('::')[0]
            if bank not in bank_heaps:
                path=root/'raw/db'/(bank+'.bin');bank_heaps[bank]=path.read_bytes() if path.is_file() else b''
            heap=bank_heaps[bank]
            if 0<=word<len(heap):
                end=heap.find(0,word)
                if end>word:
                    try:return heap[word:end].decode('utf-8')
                    except UnicodeDecodeError:pass
            return '#'+str(word)
        def events(record,key):
            values=record['fields'].get(key,{}).get('value') or []
            u32(len(values))
            for e in values:
                w=e.get('u32_words') or [0,16,16,0]
                u32(w[0]);text(bank_string(record['id'],w[1]));text(bank_string(record['id'],w[2]))
                stats['presentation_events']+=1
        failures={v['id'].split('/')[-1]:v for v in d['objectives'] if v['class']=='challenge_failure_objective'}
        for objective in objectives:
            shown=objective['fields'].get('Hash_014F34B886D669A4',{}).get('value') # DisplayInHUD (audit 2026-11-09, accessor 0x8264A850)
            u32(isinstance(shown,bool));u32(shown is True)
            # RECOVERED (DoFullCompletionTest 0x82C752A8): attrib B053106604767956 == 1 runs the hint and failure callbacks before the
            # completion predicate; otherwise completion runs first and they run only while it is not complete. Absent = 0.
            u32(objective['fields'].get('Hash_B053106604767956',{}).get('value') is True)
            events(objective,'Hash_E73C9CF0F75A6FCD') # ActivationEvents (accessor 0x82C5F9E8 reads key E73C9CF0F75A6FCD)
            # RECOVERED (cChallengeObjective ctor 0x82C726E8, loop at 0x82C731A8): ECAEB8E619A68AF3 fills the objective's +552 list,
            # which only ExecuteHintObjectives 0x82C755B8 runs: the first callback returning true starts its presentation group (the
            # callout / speech); none fails the objective. The FailureObjectives list is key 40D40861DD9A6CC6 (Num_FailureObjectives
            # 0x82C5FB90), empty for the career chain; it is not packed yet.
            refs=objective['fields'].get('Hash_ECAEB8E619A68AF3',{}).get('value') or [] # hint objectives
            resolved=[failures[r['key']] for r in refs if r.get('key') in failures]
            if len(resolved)!=len(refs):warnings.append({'id':row['id'],'issue':'Hint objective unresolved','objective':objective['name']})

            u32(len(resolved))
            for f in resolved:
                field=f['fields'].get('Hash_E13D9C326E4D98D5',{});value=field.get('value',{});source=value.get('source','') if isinstance(value,dict) else ''
                if source:
                    paths=[root/name for name in field.get('logic',[]) if name.startswith('logic/source/')]
                    assert paths and any(path.read_bytes()==source.encode('utf-8') for path in paths),(row['id'],f['id'],'failure source bytes differ')
                text(f['name']);text(source);events(f,'Hash_BD96B775B855E129')
                stats['hint_objectives']+=1
            # RECOVERED: FailureObjectives = attrib 40D40861DD9A6CC6 (Num_FailureObjectives 0x82C5FB90), inline script handlers
            # (source + two text slots); EvaluateFailureObjectives 0x82C75490 returns the first that is true -> objectivefailed
            # (message 0x2DB67C46). Slot 12 is the failure text GetObjectiveFailureHALText returns ("Hit the hip!"); empty for the FTLs.
            failure_values=objective['fields'].get('Hash_40D40861DD9A6CC6',{}).get('value') or []
            u32(len(failure_values))
            for k,fv in enumerate(failure_values):
                text(objective['name']+'_failure_'+str(k));text(fv.get('source','') if isinstance(fv,dict) else '')
                text(((fv.get('strings_at_offsets') or {}).get('12','')) if isinstance(fv,dict) else '')
                stats['failure_objectives']+=1
        # S3MIS021: preserve alternative Kill It groups separately, including shared objective records.
        u32(owned_groups[0][1] if owned_groups else 0)
        u32(len(killed_it_groups))
        for members,points in killed_it_groups:
            u32(points)
            u32(len(members))
            for index in members:u32(index)
        stats['killed_it_missions']+=bool(killed_it_groups)
        stats['killed_it_groups']+=len(killed_it_groups)
    # Map teleports are fe_locations, separate from mission definitions.
    map_locations=[]
    for row in collections_rows:
        if row['class']!='fe_locations' or row['package']:continue
        fields=row['fields']
        if fields.get('World',{}).get('value',{}).get('name','').lower()!=a.district.lower():continue
        name=fields['location']['value']['locator']
        matches=[v for v in locators if v['district']==a.district and v['locator'].lower()==name.lower()]
        if len(matches)!=1:raise ValueError('Map destination missing/ambiguous: '+row['name'])
        description=fields.get('Description',{}).get('value','')
        map_locations.append({'id':'fe:'+row['name'],'title':localized(fields['Hash_174B301910A902C9']['value']),'description':localized(description),'locator':name,'matrix':matches[0]['matrix'],'source':row['id'],'locator_source':matches[0]['source']})
    u32(len(map_locations))
    for location in map_locations:
        for field in ['id','title','description','locator']:text(location[field])
        floats([v for column in location['matrix'] for v in column])
    stats['map_locations']=len(map_locations)
    records=read(a.catalog/'map-listings.json');byname={r['name']:r for r in records if r['class']=='map_filter'}
    filter_order=['ots','training','gettingstarted','pro','film','photo','deathrace','1up','followtheleader','otl','street','vert','hallofmeat','skate','promotional']
    filters=[];u32(len(filter_order))
    for name in filter_order:
        record=byname[name];fields=record['fields']
        label_field=fields.get('HalID') or fields.get('Hash_6766EFD84D74F4F0',{})
        if not label_field or 'value' not in label_field:raise ValueError('Map filter has no retail label: '+name)
        label=label_field.get('localized') or localized(label_field['value']);helper_field=fields.get('Hash_5FBB2C3F59FC6F1A',{})
        helper=helper_field.get('localized') or localized(helper_field.get('value','').strip())
        filter_field=fields.get('Filter') or fields.get('Hash_5604268225257009',{})
        source=filter_field.get('value',{}).get('source','')
        if not source:raise ValueError('Map filter has no retail predicate: '+name)
        for value in [name,label,helper,source]:text(value)
        filters.append({'id':name,'label':label,'helper':helper,'source':source,'record':record['id']})

    progression=read(a.catalog/'progression.json')
    for record in progression:record['_root']=a.catalog
    if a.all_worlds:  # each DLC pack's own progression banks (tools/dlc/export_dlc_missions.py), Lua paths relative to the package folder
        for bank in sorted((a.catalog/'dlc').glob('*/progression.json')):
            for record in read(bank):record['_root']=bank.parent;progression.append(record)
    handlers={}
    queries={'ChallengeStatus.GetChallengeCompletionLevel'}
    def branch_split(proto):
        # The handler's function (h_<key>, prototype 0): the PCs inside forward if/else blocks, or None when it loops / jumps back.
        inner=proto['prototypes'][0] if proto.get('prototypes') else proto
        conditional=set()
        for i in inner['instructions']:
            if i['op'] in ('FORLOOP','FORPREP','TFORLOOP'):return None
            if i['op']=='JMP':
                if i['sBx']<0:return None
                conditional.update(range(i['pc']+1,i['pc']+1+i['sBx']))
        return conditional
    def straight_calls(handler):
        b=handler.get('branch') or set()
        return [c for c in handler['calls'] if not (c['prototype']=='root/0' and c['pc'] in b)]
    def conditional_calls(handler):
        b=handler.get('branch') or set()
        return [c for c in handler['calls'] if c['prototype']=='root/0' and c['pc'] in b]
    def packable(handler):
        if not any(c['has_control_flow'] for c in handler['calls']):return True
        if handler.get('branch') is None:return False
        if any(c['prototype'] not in ('root','root/0') for c in handler['calls']):return False
        return all(c['call']=='Unlock.UnlockProgressionReward' or c['call'] in not_ported for c in conditional_calls(handler))
    for record in progression:
        if record['class']!='progression_handler':continue
        for field in record['fields'].values():
            for logic in field.get('logic',[]):
                parsed=record['_root']/Path(logic).with_suffix('.json')
                if parsed.exists():
                    proto=read(parsed)['prototype']
                    handlers[record['name']]={'source':logic,'calls':calls(proto),'dlc':record['_root']!=a.catalog,'branch':branch_split(proto)}
    # 2026-11-12: a handler whose only control flow is forward if/else blocks around reward unlocks (photo_univ_05_complete:
    # `if GetChallengeCompletionLevel('photo_univ_05') == Owned then reward sbm_single_photo_own else sbm_single_photo_kill`, RECOVERED
    # bytecode PCs 169-188) still runs its straight-line calls on every path: those are packed, the branch's rewards are left out
    # (logged as a warning; the reward unlock is not ported). Loops, backward jumps or other calls inside a branch keep it out.
    # SignUp.SetAutoSignUp(id): the completion script opens that challenge's sign-up next (RECOVERED from e.g. ftl_univ_02_complete).
    # S3MIS020: Unlock.UnlockProgressionReward (the park tutorials' 'tutorial_single' etc.) is carried so the career log can name the
    # reward; the reward unlock itself is not ported.
    groups={};group_names={} # progression_group key / name -> member challenge names (field EC1C213BBDBF1A68, RECOVERED kind 1 data)
    for record in progression:
        if record['class']=='progression_group':
            members=record['fields'].get('Hash_EC1C213BBDBF1A68',{}).get('value',[])
            names=[m['name'] for m in members if isinstance(m,dict) and m.get('name')]
            groups[record['id'].rsplit('/',1)[-1].upper()]=names;group_names[record['name']]=names
    # Calls whose effect the port does not run (presentation, brand tiers, achievements, teammates, skate feed): a handler using them is
    # still packed for its career operations, each listed in the warnings. ChallengeStatus.ActivateChallengeGroup(name) is packed as an
    # ActivateChallenge of every member of that progression_group (INFERRED from the group data; 82C1... binding not traced).
    not_ported={'TeamBrand.UnlockTier','Achievement.GrantAchievement','SkateFeed.SendMessage','Notifications101.Show101','Unlock.MilestoneEarned',
                'Unlock.UnlockTeammate','Progression.HideScreen','Progression.UnhideScreen','TeamBrand.LoadChallengeCareerPhoto','TeamBrand.UnloadChallengeCareerPhoto',
                'Discovery.AllowDiscovery'}
    methods={'ChallengeStatus.ActivateChallenge','ChallengeStatus.DeactivateChallenge','Actions.ActivateAction','SignUp.SetAutoSignUp','Unlock.UnlockProgressionReward'}
    def operations(handler):
        ops=[]
        for c in straight_calls(handler):
            if not c['args'] or not isinstance(c['args'][0],str):continue
            if c['call'] in methods:ops.append({'method':c['call'],'target':c['args'][0]})
            elif c['call']=='ChallengeStatus.ActivateChallengeGroup':
                ops+=[{'method':'ChallengeStatus.ActivateChallenge','target':m} for m in group_names.get(c['args'][0],[])]
        return ops
    start=handlers['progression_stategraph/starting_stategraph/initial/stateenter']
    assert not any(c['has_control_flow'] for c in start['calls'])
    career_start=operations(start)
    # A DLC pack's starting graph (mmcn_starting_stategraph, dlc_sanitarium_starting_stategraph ...): its challenges' activations join the
    # career start when its handler is a plain list of the supported calls. INFERRED: the game enters each mounted pack's starting graph
    # (the mount / progression hook is not traced in TU3).
    for name in sorted(handlers):
        if handlers[name]['dlc'] and name.endswith('_starting_stategraph/initial/stateenter'): # the base groups' own *_starting graphs run later
            if any(c['has_control_flow'] for c in handlers[name]['calls']):warnings.append({'issue':'DLC starting graph has control flow; not packed','handler':name});continue
            career_start+=operations(handlers[name]);stats['dlc_starting_graphs']+=1
    mission_keys={r['key']:r['id'] for r in reversed(missions_rows) if r.get('key')}
    completion_actions=[]
    for record in progression:
        if record['class']!='progression_action':continue
        fields=record['fields'];triggers=fields.get('Hash_40417FF1EFEFD7DB',{}).get('value',[])
        # S3MIS022: every Observatory::tObservatoryTrigger (24 bytes: u32 kind, u32 pad, u64 target, u64 value; RECOVERED 82C1CA48, all
        # must hold, research/SAVE_CAREER.md 3.1). Kind 2: challenge `target` completed (any tier); kind 1: at least `value` completed
        # challenges in progression_group `target` (members packed by name); kinds 0/4/5 (board sales, lifetime cash, cash balance) and 3
        # (script-fired) are packed with their value and are never satisfied by the port (no RewardData); kinds > 5 hold vacuously.
        packed_triggers=[];mission=''
        for trigger in triggers:
            raw=bytes.fromhex(trigger['raw_hex'])
            if len(raw)!=24:packed_triggers=None;break
            kind,_pad,target,value=struct.unpack('>IIQQ',raw)
            ids=[]
            if kind==2:
                ids=[mission_keys.get('%016X'%target,'%016X'%target)]
                if not mission:mission=ids[0]
            elif kind==1:
                group=groups.get('%016X'%target)
                if group is None:packed_triggers=None;break
                ids=group
            packed_triggers.append({'kind':kind,'value':value,'ids':ids})
        if packed_triggers is None:continue
        graph_ref=fields.get('StateGraph') or fields.get('Hash_7867A00C3A6F893C',{})
        graph=graph_ref.get('value',{}).get('name')
        handler=handlers.get('progression_stategraph/'+str(graph)+'/initial/stateenter')
        if not handler or not packable(handler):continue
        # Only straight-line handlers with the supported callback surface. S3MIS020: Events.DeferEventsAndChangeState is a state change
        # like ChangeState, and a chain of straight-line states is followed to 'complete' (tut_skpk_univ_01: initial ->
        # meet_photographers swaps the park teleports; ftl_univ_03: trigger_reda_leave -> trigger_startpark_intro carry no operations).
        allowed=methods|not_ported|{'ChangeState','SignUp.SetAutoSignUp','Events.DeferEventsAndChangeState','Events.ExecuteEventsAndChangeState','ChallengeStatus.ActivateChallengeGroup'}
        change_calls=('ChangeState','Events.DeferEventsAndChangeState','Events.ExecuteEventsAndChangeState')
        ops=[];state_handler=handler;state='initial';seen=set();ok=True
        while True:
            if any(c['call'] not in allowed|queries for c in straight_calls(state_handler)):ok=False;break
            for c in conditional_calls(state_handler):
                warnings.append({'id':record['name'],'issue':'Completion-level branch not packed: '+c['call']+' '+json.dumps(c['args'])})
            for c in straight_calls(state_handler):
                if c['call'] in not_ported:warnings.append({'id':record['name'],'issue':'Not ported (career operations still packed): '+c['call']+' '+json.dumps(c['args'],default=str)})
            changes=[c['args'] for c in state_handler['calls'] if c['call'] in change_calls]
            ops+=operations(state_handler)
            if not changes and state!='initial':
                # A state that waits for its presentation to finish (photo_anyw_11 billboard_1_celebration: the TeamBrand photo screen sends
                # challengeteambrandimagecomplete, whose handler checks message.RequestID == vars.RequestID and changes state; RECOVERED
                # bytecode). The port shows no such screen: its completion message is assumed (INFERRED), for hudcomplete /
                # challengeteambrandimagecomplete handlers whose only call is one literal state change. Popup answers (hudyes / hudno) stop here.
                waits=[handlers[k] for k in (f'progression_stategraph/{graph}/{state}/{m}' for m in ('hudcomplete','challengeteambrandimagecomplete')) if k in handlers]
                if len(waits)==1 and len(waits[0]['calls'])==1 and waits[0]['calls'][0]['call'] in change_calls and len(waits[0]['calls'][0]['args'])==1 and isinstance(waits[0]['calls'][0]['args'][0],str):
                    changes=[waits[0]['calls'][0]['args']]
                    warnings.append({'id':record['name'],'issue':'Presentation wait in state '+state+' assumed complete (screen not ported)'})
            if len(changes)!=1 or len(changes[0])!=1 or not isinstance(changes[0][0],str):ok=state!='initial';break
            nxt=changes[0][0]
            if nxt=='complete' or nxt in seen:break
            seen.add(nxt)
            following=handlers.get('progression_stategraph/'+str(graph)+'/'+nxt+'/stateenter')
            if not following or not packable(following):
                # e.g. film_univ_05's trigger_baton_pass NIS: presentation the port does not run - recorded as a warning.
                warnings.append({'id':record['name'],'issue':'Completion action continues to state '+nxt+' (not ported); the earlier operations are applied'});break
            state_handler=following;state=nxt
        if not ok:continue
        completion_actions.append({'id':record['name'],'mission':mission,'source':handler['source'],'operations':ops,'triggers':packed_triggers})
    def emit_operations(ops):
        u32(len(ops))
        for op in ops:text(op['method']);text(op['target'])
    category=next(r for r in records if r['class']=='map_category' and r['name']==a.district.lower())
    category_field=category['fields']['Hash_465698DD3CC73CA2'];category_title=category_field.get('localized') or localized(category_field['value'])
    text(category_title)
    # v8: the Locations tab districts in the retail listing order (progression_locations_* map_listings, order field 982BD1EAE2334504),
    # base and DLC (each package adds its own listing, e.g. progression_locations_dlc_maloofmoneycup order 7).
    # Each district is a map_filter: label HalID, helper 5FBB2C3F59FC6F1A, members = fe_locations whose World is the world named in its
    # Lua filter (IsLocationInWorld), the locator found in that world's stream. The skate.Park group's filter runs over world records:
    # IsSkatePark == true and AllowInSkateParksTab == true (its Lua source); each row is packed as park:<world> at the world's start locator.
    LISTING,ORDER,FILTER,HALID,HELPER,FE_WORLD,FE_LOCATION,FE_TITLE,FE_DESCRIPTION='E0762EA3F90C9EEB','982BD1EAE2334504','5604268225257009','6766EFD84D74F4F0','5FBB2C3F59FC6F1A','7565CD2A80E93A5E','61422BD0D7AC4BF6','174B301910A902C9','6B0BD2BAE508B742'
    listing_filters={}
    for row in collections_rows:
        if row['class']=='map_filter':listing_filters.setdefault(row['key'],row)
    ordered=sorted((r for r in collections_rows if r['class']=='map_listing' and 'ression_locations_' in r['name']),key=lambda r:fid(r,ORDER))
    districts=[]
    for listing in ordered:
        target=fid(listing,LISTING);flt=listing_filters.get(target['key']) if isinstance(target,dict) else None
        source=(fid(flt,FILTER) or {}).get('source','') if flt else ''
        world=re.search(r'IsLocationInWorld\(\s*item,\s*"([a-z_]+)"',source)
        label=localized(fid(flt,HALID) or '') if flt else '';helper=localized((fid(flt,HELPER) or '').strip()) if flt else ''
        if flt and not world and 'item.IsSkatePark == true' in source and 'item.AllowInSkateParksTab == true' in source:
            parks=[]
            for w in sorted(worlds.values(),key=lambda w:(w['package'],w['world'])):
                if not (w['skate_park'] and w['parks_tab']):continue
                if not w['start']:warnings.append({'issue':'Park start locator missing','world':w['world'],'locator':w['start_locator']});continue
                parks.append({'id':'park:'+w['world'],'title':w['title'],'description':'','locator':w['start_locator'],'matrix':w['start'],'district':w['stream']})
            districts.append({'world':'','title':label,'helper':helper,'locations':parks})
            continue
        if not flt or not world:warnings.append({'issue':'Locations listing not packed (not an fe_locations filter)','listing':listing['name'],'filter':target['name'] if isinstance(target,dict) else ''});continue
        world=world.group(1);stream=worlds.get(world,{}).get('stream') or world;members=[]
        for row in collections_rows:
            if row['class']!='fe_locations':continue
            w=fid(row,FE_WORLD)
            if not isinstance(w,dict) or w.get('name','').lower()!=world:continue
            name=(fid(row,FE_LOCATION) or {}).get('locator','')
            matches=[v for v in locators if v['district'].lower()==stream.lower() and v['locator'].lower()==name.lower()]
            if len(matches)!=1:warnings.append({'issue':'Map destination missing/ambiguous','id':row['name'],'world':world});continue
            members.append({'id':'fe:'+row['name'],'title':localized(fid(row,FE_TITLE) or ''),'description':localized(fid(row,FE_DESCRIPTION) or ''),'locator':name,'matrix':matches[0]['matrix'],'district':matches[0]['district']})
        districts.append({'world':members[0]['district'] if members else stream,'title':label,'helper':helper,'locations':members})
    u32(len(districts))
    for district in districts:
        text(district['world']);text(district['title']);text(district['helper']);u32(len(district['locations']))
        for location in district['locations']:
            for field in ['id','title','description','locator']:text(location[field])
            floats([v for column in location['matrix'] for v in column])
    stats['map_districts']=len(districts)
    emit_operations(career_start);u32(len(completion_actions))
    for action in completion_actions:
        for key in ['id','mission','source']:text(action[key])
        emit_operations(action['operations'])
        u32(len(action['triggers']))
        for trigger in action['triggers']:
            u32(trigger['kind']);u32(trigger['value']&0xFFFFFFFF);u32(trigger['value']>>32);u32(len(trigger['ids']))
            for i in trigger['ids']:text(i)
    a.out.parent.mkdir(parents=True,exist_ok=True);a.out.write_bytes(out)
    report={'format':'S3MIS022','district':a.district,'missions':len(selected),'counts':dict(stats),'warnings':warnings,'sha256':hashlib.sha256(out).hexdigest(),'source_details':provenance,'map_locations':map_locations,'map_districts':[{'world':d['world'],'title':d['title'],'locations':[l['id'] for l in d['locations']]} for d in districts],'map_filters':filters,'career_start':career_start,'career_start_source':start['source'],'completion_actions':completion_actions,'scope':'Original predicates and supported startup/single-completion progression actions. Per-objective HUD checkbox/fraction row type and raw eTriggerActivationMode are copied from retail challenge_objective fields. Mode 5 evaluation is gated by available sequence telemetry; native HUD row scheduling and other activation modes remain unported. FTL player and leader start slots are separate matrices from the retail locator record. Full native scheduler/profile/save and other Observatory triggers remain unported. Text slot12 is retained as a display hint, not a verified native field role.'}
    a.out.with_suffix('.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    print(json.dumps({k:v for k,v in report.items() if k!='source_details'},indent=2))


if __name__=='__main__':main()
