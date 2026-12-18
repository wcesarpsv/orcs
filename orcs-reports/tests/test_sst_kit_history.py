from flask import Flask
from inventory import register_routes

KIT='20000000-0000-0000-0000-000000000001'


def test_kit_history_uses_authenticated_rpc_and_cursor():
    app=Flask(__name__)
    calls=[]
    def cloud(method,path,payload=None):
        calls.append((method,path,payload))
        if path.startswith('orcs_sst_members?'):
            return [{'active':True}]
        return {'events':[], 'scope':'mine', 'next_before':None}
    register_routes(app,cloud)
    with app.test_client() as c:
        r=c.get('/api/sst-kits/'+KIT+'/history?before=21')
        assert r.status_code==200 and r.headers['Cache-Control']=='private, no-store'
        assert calls[-1]==('POST','rpc/orcs_sst_kit_history',{'p_kit':KIT,'p_before':21})
        r=c.get('/api/sst-kits/history')
        assert r.status_code==200
        assert calls[-1][2]=={'p_kit':None,'p_before':None}
        n=len([c for c in calls if c[0]=='POST'])
        for invalid in ('0','bad','9223372036854775808'):
            assert c.get('/api/sst-kits/history?before='+invalid).status_code==400
        assert len([c for c in calls if c[0]=='POST'])==n


def test_kit_history_does_not_reach_rpc_without_approved_user():
    app=Flask(__name__)
    calls=[]
    def cloud(method,path,payload=None):
        calls.append(path)
        return []
    register_routes(app,cloud)
    with app.test_client() as c:
        assert c.get('/api/sst-kits/history').status_code==401
    assert len(calls)==1 and calls[0].startswith('orcs_sst_members?')
