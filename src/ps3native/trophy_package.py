"""Validate original signed trophy resources before registering their identity."""
import hashlib
import hmac
from pathlib import Path
import re
import struct
import sys
import xml.etree.ElementTree as ET

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from ps3native.trophy_reference import audited_image


def signed_catalog(data, image):
    # np_trophy_util 4.93 0x3B20C..0x3B418 and its streaming finalization.
    prefix = b'<!--Sce-Np-Trophy-Signature: '
    if len(data)<353 or not data.startswith(prefix) or data[349:353]!=b'-->\n':
        raise ValueError('Unsupported signed trophy catalog framing')
    encoded=data[29:349]
    if not re.fullmatch(rb'[0-9a-fA-F]{320}',encoded):
        raise ValueError('Invalid trophy catalog signature encoding')
    signature=bytes.fromhex(encoded.decode('ascii'));body=data[353:]
    version=struct.unpack_from('>I',image,0x55E68)[0]
    if signature[:4]!=bytes.fromhex('4c39b98c') or int.from_bytes(signature[4:6],'big')!=version:
        raise ValueError('Unsupported trophy catalog signature identity')
    if any(signature[6:12]):
        raise ValueError('Unsupported trophy catalog signature header')
    message=body+signature[:12]
    if not hmac.compare_digest(hmac.new(image[0x55F70:0x55FB0],message,hashlib.sha1).digest(),signature[12:32]):
        raise ValueError('Invalid trophy catalog HMAC')
    modulus=sum(struct.unpack_from('>Q',image,0x55E70+8*i)[0]<<(64*i) for i in range(16))
    value=int.from_bytes(signature[32:],'big')
    if modulus.bit_length()!=1024 or value>=modulus:
        raise ValueError('Invalid trophy catalog RSA input')
    digest=hashlib.sha1(message+signature[12:32]).digest()
    expected=b'\0\1'+b'\xff'*90+b'\0'+bytes.fromhex('3021300906052b0e03021a05000414')+digest
    if not hmac.compare_digest(pow(value,65537,modulus).to_bytes(128,'big'),expected):
        raise ValueError('Invalid trophy catalog RSA signature')
    root=ET.fromstring(body)
    identity=root.findtext('npcommid')
    if root.tag!='trophyconf' or not identity or not re.fullmatch(r'NPWR[0-9]{5}_[0-9]{2}',identity):
        raise ValueError('Unsupported trophy catalog identity')
    if root.get('version') not in ('1.0','1.1') or len(root.findall('npcommid'))!=1 or root.findall('group'):
        raise ValueError('Unsupported trophy catalog version or groups')
    trophies=root.findall('trophy')
    ids=[int(t.attrib['id']) for t in trophies]
    if not ids or len(ids)>128 or sorted(ids)!=list(range(len(ids))):
        raise ValueError('Unsupported trophy catalog ID layout')
    entries=[]
    for trophy in sorted(trophies,key=lambda t:int(t.attrib['id'])):
        grade=trophy.get('ttype');hidden=trophy.get('hidden');parent=trophy.get('pid')
        if grade not in ('P','G','S','B') or hidden not in ('yes','no') or parent is None or not re.fullmatch(r'-1|[0-9]{1,3}',parent):
            raise ValueError('Unsupported trophy catalog attributes')
        parent=int(parent)
        if parent>=len(ids) or parent==int(trophy.attrib['id']):
            raise ValueError('Invalid trophy parent')
        if trophy.get('gid', '0')!='0':
            raise ValueError('Trophy groups require a supported persistence contract')
        entries.append({'grade':('P','G','S','B').index(grade)+1,'hidden':hidden=='yes','parent':parent})
    for entry in entries:
        if entry['parent']>=0 and (entry['grade']==1 or entries[entry['parent']]['grade']!=1):
            raise ValueError('Trophy parent must be platinum')
    result={'identity':identity,'entries':entries}
    if root.findall('title-name') or root.findall('title-detail'):
        for field,limit in (('title-name',128),('title-detail',1024)):
            nodes=root.findall(field)
            if len(nodes)!=1 or len(nodes[0]) or nodes[0].text is None or '\0' in nodes[0].text or len(nodes[0].text.encode('utf-8'))>=limit:
                raise ValueError('Invalid trophy title metadata')
        result['title']=root.findtext('title-name');result['description']=root.findtext('title-detail')
    return result


def package(source, firmware):
    with Path(source).open('rb') as stream:
        data=stream.read(64*1024*1024+1)
    if not 64<=len(data)<=64*1024*1024:
        raise ValueError('Trophy package input exceeds supported bounds')
    magic,version,size,count,width=struct.unpack_from('>IIQII',data)
    if magic!=0xDCA24D00 or version!=1 or size!=len(data) or width!=64 or not 0<count<=1024 or 64+count*width>size:
        raise ValueError('Unsupported or malformed trophy package header')
    entries={};ranges=[];first=64+count*width
    for index in range(count):
        entry=data[64+index*width:64+(index+1)*width]
        name=entry[:32].split(b'\0')[0].decode('ascii')
        offset,length=struct.unpack_from('>QQ',entry,32)
        if not re.fullmatch(r'[A-Za-z0-9_.-]{1,31}',name) or name in ('.','..') or name.casefold() in entries:
            raise ValueError('Invalid or duplicate trophy resource name')
        if offset<first or offset>size or length>size-offset or any(offset<end and start<offset+length for start,end in ranges):
            raise ValueError('Trophy resource exceeds its package or overlaps')
        entries[name.casefold()]=(offset,length);ranges.append((offset,offset+length))
    if 'tropconf.sfm' not in entries:
        raise ValueError('Trophy package has no signed catalog')
    offset,length=entries['tropconf.sfm']
    if not 353<length<=1024*1024:
        raise ValueError('Trophy catalog exceeds supported bounds')
    image=audited_image(firmware)
    catalog=signed_catalog(data[offset:offset+length],image)
    localized=[]
    for name,(offset,length) in entries.items():
        if name!='trop.sfm' and not re.fullmatch(r'trop_[0-9]{2}\.sfm',name):continue
        if not 353<length<=1024*1024:raise ValueError('Trophy localization exceeds supported bounds')
        text=signed_catalog(data[offset:offset+length],image)
        if text['identity']!=catalog['identity'] or text['entries']!=catalog['entries'] or 'title' not in text:
            raise ValueError('Trophy localization does not match its authenticated catalog')
        localized.append({'language':-1 if name=='trop.sfm' else int(name[5:7]),'title':text['title'],'description':text['description']})
    result={**catalog,'size':size,'sha256':hashlib.sha256(data).hexdigest()}
    if localized:result['localized']=localized
    return result


def generate(source,firmware,output):
    verified=package(source,firmware)
    text='#include "native_trophy.h"\nnamespace {\nstatic const uint8_t digest[]={'+','.join(str(b) for b in bytes.fromhex(verified['sha256']))+'};\n'
    text+='static const ps3_native_trophy_entry entries[]={'+','.join('{'+str(e['grade'])+','+str(int(e['hidden']))+','+str(e['parent'])+'}' for e in verified['entries'])+'};\n'
    text+='struct Package { Package() { ps3_native_trophy_package_register("'+verified['identity']+'",'+str(verified['size'])+'ull,digest,entries,'+str(len(verified['entries']))+');'
    for entry in verified.get('localized',[]):
        literal=lambda value:'"'+''.join('\\%03o'%byte for byte in value.encode('utf-8'))+'"'
        text+='ps3_native_trophy_text_register("'+verified['identity']+'",'+str(entry['language'])+','+literal(entry['title'])+','+literal(entry['description'])+');'
    text+=' } }; Package package; }\n'
    output=Path(output)
    if not output.is_file() or output.read_text(encoding='utf-8')!=text:
        output.parent.mkdir(parents=True,exist_ok=True);output.write_text(text,encoding='utf-8',newline='\n')


if __name__=='__main__':
    generate(sys.argv[1],sys.argv[2],sys.argv[3])
