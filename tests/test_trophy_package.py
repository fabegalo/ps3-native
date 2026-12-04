from pathlib import Path
import hashlib
import hmac
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'src'))
from ps3native.trophy_package import package, signed_catalog, generate

# Own synthetic RSA key, used only for parser/signature regressions.
N = int('e7e97ba5b1863c9744cbd2184ceae058bf028195d13c2656218976a29e82fcdebe8c846b91f01b0a1da3540896c340ca1ce2dbfab240d7bfcfaf5896c3f2593fb5fbb962fac0ad43f57c103f07ad960b9c3ea8e7fdafbc6cba41ca95b0dd777c06dfbe705f99d465549ce84d5fa4097788c032fefb1ea025135e2cd5e1aaa96b',16)
D = int('b16804f48dc71896c743fc2626c10e7a15347f98f204c776e014de322c7c1ba0f1b7609d4178a1d6ad31825947ab79e6a30e50258932dd58983194dd506c162497e0dee9f9ee4b76302758182cf132c876edb68994b9a758b008311d8e95a73b75e2afd117797ecd3b36b774f7d88e5faf107e757d8d496a28c1301a0426eec1',16)
KEY = b'K'*64

def fixture(body=None):
    image=bytearray(0x56000);struct.pack_into('>I',image,0x55E68,256)
    for i in range(16):struct.pack_into('>Q',image,0x55E70+8*i,(N>>(64*i))&((1<<64)-1))
    image[0x55F70:0x55FB0]=KEY
    if body is None:body=b'<trophyconf version="1.1"><npcommid>NPWR00001_00</npcommid><trophy id="0" ttype="B" hidden="no" pid="-1"/></trophyconf>'
    header=bytes.fromhex('4c39b98c0100000000000000')
    mac=hmac.new(KEY,body+header,hashlib.sha1).digest()
    digest=hashlib.sha1(body+header+mac).digest()
    encoded=b'\0\1'+b'\xff'*90+b'\0'+bytes.fromhex('3021300906052b0e03021a05000414')+digest
    signature=pow(int.from_bytes(encoded,'big'),D,N).to_bytes(128,'big')
    catalog=b'<!--Sce-Np-Trophy-Signature: '+(header+mac+signature).hex().encode()+b'-->\n'+body
    data=bytearray(128+len(catalog));struct.pack_into('>IIQII',data,0,0xDCA24D00,1,len(data),1,64)
    data[64:76]=b'TROPCONF.SFM';struct.pack_into('>QQI',data,96,128,len(catalog),1);data[128:]=catalog
    return image,data,catalog

class TrophyPackageTests(unittest.TestCase):
    def test_localized_metadata_signature_bounds_and_generation(self):
        image,_,catalog=fixture()
        def localized(title='Ação 🐦',description='Own description',grade='B'):
            body=('<trophyconf version="1.1"><npcommid>NPWR00001_00</npcommid><title-name>'+title+'</title-name><title-detail>'+description+'</title-detail><trophy id="0" ttype="'+grade+'" hidden="no" pid="-1"/></trophyconf>').encode()
            return fixture(body)[2]
        def archive(parts):
            result=bytearray(64+64*len(parts))
            for index,(name,payload) in enumerate(parts):
                entry=64+64*index;result[entry:entry+len(name)]=name.encode()
                struct.pack_into('>QQI',result,entry+32,len(result),len(payload),1);result.extend(payload)
            struct.pack_into('>IIQII',result,0,0xDCA24D00,1,len(result),len(parts),64)
            return result
        with tempfile.TemporaryDirectory() as tmp,patch('ps3native.trophy_package.audited_image',return_value=image):
            source=Path(tmp)/'own.trp';out=Path(tmp)/'generated.cpp'
            parts=[('TROPCONF.SFM',catalog),('TROP.SFM',localized('Default')),('TROP_17.SFM',localized())]
            source.write_bytes(archive(parts));verified=package(source,'own.prx')
            self.assertEqual(verified['localized'][1],{'language':17,'title':'Ação 🐦','description':'Own description'})
            generate(source,'own.prx',out)
            self.assertIn('\\303\\247',out.read_text());self.assertIn('\\360\\237\\220\\246',out.read_text())
            self.assertNotIn('\\ud83d',out.read_text())
            corrupt=bytearray(localized());corrupt[-20]^=1
            for payload in (corrupt,localized(grade='G'),localized(title='x'*128),localized(description='é'*512)):
                source.write_bytes(archive(parts[:2]+[('TROP_17.SFM',payload)]))
                with self.assertRaises(ValueError):package(source,'own.prx')

    def test_authenticated_catalog_and_mutations(self):
        image,data,catalog=fixture()
        self.assertEqual(signed_catalog(catalog,image),{'identity':'NPWR00001_00','entries':[{'grade':4,'hidden':False,'parent':-1}]})
        for offset in (0,29,37,41,53,93,347,349,360,len(catalog)-1):
            corrupt=bytearray(catalog);corrupt[offset]^=1
            with self.subTest(offset=offset),self.assertRaises(ValueError):signed_catalog(corrupt,image)
        corrupt=bytearray(image);corrupt[0x55F70]^=1
        with self.assertRaises(ValueError):signed_catalog(catalog,corrupt)
        corrupt=bytearray(image);corrupt[0x55E70]^=1
        with self.assertRaises(ValueError):signed_catalog(catalog,corrupt)

    def test_archive_bounds_overlap_identity_and_generation(self):
        image,data,catalog=fixture()
        with tempfile.TemporaryDirectory() as tmp,patch('ps3native.trophy_package.audited_image',return_value=image):
            source=Path(tmp)/'own.trp';source.write_bytes(data)
            expected={'identity':'NPWR00001_00','entries':[{'grade':4,'hidden':False,'parent':-1}],'size':len(data),'sha256':hashlib.sha256(data).hexdigest()}
            self.assertEqual(package(source,'own.prx'),expected)
            out=Path(tmp)/'generated.cpp';generate(source,'own.prx',out)
            self.assertIn('NPWR00001_00',out.read_text());before=out.stat().st_mtime_ns
            generate(source,'own.prx',out);self.assertEqual(out.stat().st_mtime_ns,before)
            for offset,fmt,value in ((4,'>I',2),(8,'>Q',len(data)+1),(16,'>I',1024),(20,'>I',32),(96,'>Q',64),(104,'>Q',len(data))):
                corrupt=bytearray(data);struct.pack_into(fmt,corrupt,offset,value);source.write_bytes(corrupt)
                with self.subTest(offset=offset),self.assertRaises(ValueError):package(source,'own.prx')
            source.write_bytes(data+bytes(64*1024*1024))
            with self.assertRaises(ValueError):package(source,'own.prx')

    def test_parent_grade_hidden_and_id_order(self):
        image,data,catalog=fixture(b'<trophyconf version="1.1"><npcommid>NPWR00001_00</npcommid><trophy id="1" ttype="G" hidden="yes" pid="000"/><trophy id="0" ttype="P" hidden="no" pid="-1"/></trophyconf>')
        self.assertEqual(signed_catalog(catalog,image)['entries'],[{'grade':1,'hidden':False,'parent':-1},{'grade':2,'hidden':True,'parent':0}])

    def test_authenticated_metadata_rejects_unknown_or_invalid_attributes(self):
        for attributes in ('ttype="X" hidden="no" pid="-1"','ttype="B" hidden="maybe" pid="-1"',
                           'ttype="B" hidden="no" pid="0"','ttype="B" hidden="no" pid="-1" gid="1"',''):
            image,data,catalog=fixture(('<trophyconf version="1.1"><npcommid>NPWR00001_00</npcommid><trophy id="0" '+attributes+'/></trophyconf>').encode())
            with self.subTest(attributes=attributes),self.assertRaises(ValueError):signed_catalog(catalog,image)

if __name__=='__main__':unittest.main()
