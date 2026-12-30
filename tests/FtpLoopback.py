import concurrent.futures,hashlib,json,logging,os,secrets,subprocess,sys,tempfile,threading
from pathlib import Path
from collections import Counter
ROOT = Path(__file__).resolve().parents[1]
os.chdir(str(ROOT))
if not __debug__:
    sys.exit('Run without -O to enable all checks')
sys.path.insert(0,str(ROOT / 'tests/vendor'))
client = ROOT / 'bin' / ('filetransferclienttest.exe' if os.name == 'nt' else 'filetransferclienttest')
if not client.is_file():
    sys.exit('Missing ' + str(client))
from pyftpdlib.handlers import FTPHandler
from pyftpdlib.servers import FTPServer
from pyftpdlib.authorizers import DummyAuthorizer
from pyftpdlib.filesystems import AbstractedFS
logging.disable(logging.CRITICAL)
os.umask(0o077)
env=os.environ.copy()
summary=[]
def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def exercise(codec,listing):
    with tempfile.TemporaryDirectory(dir='.') as run:
        work=Path(run).resolve()
        home=work/'remote'
        home.mkdir()
        pw=secrets.token_hex(20)
        auth=DummyAuthorizer()
        auth.add_user('loop',pw,str(home),perm='elradfmw')
        counts=Counter()
        received={}
        sent={}
        renamed=[]
        class Files(AbstractedFS):
            def format_list(self,*a,**kw):
                for row in super().format_list(*a,**kw):
                    yield row.decode('utf8').encode(listing)
        class Handler(FTPHandler):
            authorizer=auth
            abstracted_fs=Files
            def decode(self,data):
                return data.decode(codec)
            def pre_process_command(self,line,cmd,arg):
                counts[cmd]+=1
                return super().pre_process_command(line,cmd,arg)
            def on_file_received(self,file):
                received[Path(file).name]=digest(file)
            def on_file_sent(self,file):
                sent[Path(file).name]=digest(file)
            def ftp_RNTO(self,path):
                rv=super().ftp_RNTO(path)
                if Path(path).exists():
                    renamed.append((Path(path).name,digest(path)))
                return rv
        srv=FTPServer(('127.0.0.1',0),Handler)
        port=str(srv.socket.getsockname()[1])
        # 先结束轮询再关闭套接字，避免 Windows 在另一个线程执行 select 时关闭描述符。
        stop=threading.Event()
        def serve():
            while not stop.is_set():
                srv.serve_forever(timeout=0.05,blocking=False)
        worker=threading.Thread(target=serve,daemon=True)
        worker.start()
        def one(case,size,manage=False):
            src=work/('源文件 '+case+'.bin')
            src.write_bytes(os.urandom(size))
            name='中文 数据 '+case+'.bin'
            args=['ftp','127.0.0.1','loop','-',codec,str(src)]
            args=(['manage']+args+['管理 目录',port]) if manage else (args+[name,port,'--remove'])
            result=subprocess.run([str(client)]+args,input=(pw+'\n').encode(),env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=40)
            if result.returncode:
                print(result.stdout.decode(errors='replace').replace(pw,'***')[-550:],flush=True)
            ok=result.returncode==0 and received.get('测试文件.txt' if manage else name)==digest(src)
            if manage:
                ok=ok and renamed==[('测试文件_已重命名.txt',digest(src))]
            else:
                ok=ok and sent.get(name)==digest(src)
            item=dict(codec=codec,listing=listing,case=case,bytes=size,passed=ok,rc=result.returncode)
            summary.append(item)
            print(json.dumps(item),flush=True)
        try:
            one('manage',301,True)
            one('empty',0)
            one('binary',1048613)
            with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
                tasks=[pool.submit(one,'multi'+str(i),524289+i*31) for i in range(4)]
                for t in tasks:
                    t.result()
            assert not any(home.iterdir()),'leftover test files'
            print(codec,listing,'clean',dict(counts),flush=True)
            assert counts['STOR']==7 and counts['RETR']==6 and counts['RNTO']==1 and counts['DELE']==7
        finally:
            stop.set()
            worker.join(2)
            srv.close_all()
for codec,listing in [('utf8','utf8'),('gbk','gbk'),('gbk','utf8')]:
    exercise(codec,listing)
assert len(summary)==21 and all(r['passed'] for r in summary)
print('ALL PASS',len(summary))
