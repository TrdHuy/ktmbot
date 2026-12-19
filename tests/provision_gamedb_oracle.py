"""QA bootstrap helper: provision a separate SELECT-only test identity.

Call this ONLY from the isolated QA database launcher after schema import,
with the launcher's loopback port and temporary admin authentication. This is
setup DDL for an account, not a modification to role/gameplay data. Never use
in production or call from Bot Manager/Worker. The password file stays in
the private QA state directory and is excluded from evidence.
"""
import json
import os
from pathlib import Path
import secrets
import subprocess

from gamedb_oracle import TABLES


def provision(bundle, port, admin_password, private_state):
    bundle=Path(bundle).resolve(); private_state=Path(private_state).resolve()
    if not (bundle/'components.json').is_file() or not (bundle/'game-schema.sql').is_file():
        raise RuntimeError('isolated portable QA bundle required')
    if not (private_state/'mysql-password').is_file() or (private_state/'mysql-password').read_text()!=admin_password:
        raise RuntimeError('fresh local QA launcher identity required')
    if type(port) is not int or not 1<=port<=65535:
        raise RuntimeError('invalid loopback QA port')
    output=private_state/'gamedb-oracle-connection.json'
    if output.exists():
        raise RuntimeError('oracle already provisioned; use fresh QA state')
    password=secrets.token_hex(24)
    sql=f"CREATE USER 'ktm_qa_oracle'@'127.0.0.1' IDENTIFIED BY '{password}';\n"
    sql+=''.join(f"GRANT SELECT ON ktgamedb.{table} TO 'ktm_qa_oracle'@'127.0.0.1';\n" for table in TABLES)
    p=subprocess.run(['bash',str(bundle/'mysql-tool.sh'),'mysql','--protocol=TCP','-h127.0.0.1',f'-P{port}',
                      '-uroot','ktgamedb'],input=sql,env=dict(os.environ,MYSQL_PWD=admin_password),
                     text=True,capture_output=True,timeout=15)
    if p.returncode:
        raise RuntimeError('QA oracle account provisioning failed (secret output suppressed)')
    with os.fdopen(os.open(output,os.O_WRONLY|os.O_CREAT|os.O_EXCL,0o600),'w') as f:
        json.dump({'host':'127.0.0.1','port':port,'database':'ktgamedb','user':'ktm_qa_oracle','password':password},f)
    print('gamedb-oracle-account=READY select-only tables='+','.join(TABLES),flush=True)
    return output
