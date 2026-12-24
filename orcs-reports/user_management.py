"""Account management; role authority lives in Supabase, never in browser metadata."""
import os
from uuid import UUID
from datetime import datetime
from inventory import movement_date
from flask import jsonify,request,render_template
import requests as http


def register_routes(app):
    def upstream(path,payload):
        url=os.getenv('SUPABASE_URL','').rstrip('/');key=os.getenv('SUPABASE_PUBLISHABLE_KEY','')
        auth=request.headers.get('Authorization','')
        if not url or not key:raise RuntimeError('Account service is not configured.')
        if not auth.startswith('Bearer ') or not auth[7:].strip():raise PermissionError('Sign in with an approved account.')
        r=http.post(url+path,headers={'apikey':key,'Authorization':auth,'Content-Type':'application/json'},json=payload,timeout=30)
        if r.status_code in (401,403):raise PermissionError('Your account is blocked, unapproved, or does not have permission for this action.')
        if not r.ok:
            if path.startswith('/functions/'):
                message=r.json().get('error','Could not send invitation. Please retry later.')
                raise ValueError(message)
            raise ValueError('Account action failed. Reload the user list and retry.')
        return r.json()

    @app.get('/manage-users')
    def manage_users_page():return render_template('manage_users.html')

    @app.get('/inventory-reports')
    def inventory_reports_page():return render_template('inventory_reports.html')

    @app.get('/api/admin/inventory-report')
    def inventory_reports_api():
        try:
            owner=request.args.get('technician','')
            offset=int(request.args.get('offset','0'))
            data=upstream('/rest/v1/rpc/orcs_inventory_report',{
                'p_kind':request.args.get('kind','inventory'),
                'p_owner':str(UUID(owner)) if owner else None,
                'p_status':request.args.get('status','held'),'p_offset':offset})
            return jsonify(data)
        except PermissionError as exc:return jsonify(error=str(exc)),403
        except (ValueError,TypeError):return jsonify(error='Invalid report filter.'),400
        except (http.RequestException,RuntimeError):return jsonify(error='Could not load inventory reports. Retry later.'),502

    @app.post('/api/admin/inventory-date')
    def inventory_date_api():
        try:
            data=request.get_json(silent=True)
            if not isinstance(data,dict):raise ValueError('Invalid movement date request.')
            event=str(UUID(str(data.get('event_id',''))))
            day=movement_date(data.get('date'))
            expected=datetime.fromisoformat(str(data.get('expected_at','')).replace('Z','+00:00'))
            if expected.tzinfo is None:raise ValueError('Refresh the report before editing.')
            return jsonify(upstream('/rest/v1/rpc/orcs_inventory_correct_date',{'p_event':event,'p_date':day,'p_expected':expected.isoformat()}))
        except PermissionError as exc:return jsonify(error=str(exc)),403
        except (ValueError,TypeError) as exc:return jsonify(error=str(exc)),400
        except (http.RequestException,RuntimeError):return jsonify(error='Could not save date correction. Retry later.'),502

    @app.route('/api/admin/users',methods=['GET','POST','PATCH'])
    def manage_users_api():
        try:
            if request.method=='GET':
                me=upstream('/rest/v1/rpc/orcs_manage_users',{'p_action':'me'})
                if request.args.get('profile')=='1':return jsonify(user=me)
                return jsonify(user=me,users=upstream('/rest/v1/rpc/orcs_manage_users',{'p_action':'list'}))
            data=request.get_json(silent=True)
            if not isinstance(data,dict):raise ValueError('Invalid account request.')
            if request.method=='POST':
                return jsonify(upstream('/functions/v1/orcs-user-admin',{'email':data.get('email'),'role':data.get('role')}))
            target=str(UUID(str(data.get('user_id',''))));action=data.get('action')
            payload={'p_action':action,'p_target':target}
            if action=='status':
                if type(data.get('active')) is not bool:raise ValueError('Invalid account status.')
                payload['p_active']=data['active']
            elif action=='role':
                if data.get('role') not in ('technician','admin'):raise ValueError('Select Technician or Admin.')
                payload['p_role']=data['role']
            else:raise ValueError('Invalid account action.')
            return jsonify(upstream('/rest/v1/rpc/orcs_manage_users',payload))
        except PermissionError as exc:return jsonify(error=str(exc)),403
        except (ValueError,TypeError) as exc:return jsonify(error=str(exc)),400
        except (http.RequestException,RuntimeError):return jsonify(error='Account service unavailable. Please retry.'),502

    @app.before_request
    def reject_blocked_account():
        # Existing database operations use active membership in RLS/RPCs. This also
        # protects identity/template operations with an already issued access token.
        if not (request.path=='/api/session' and request.method!='DELETE' or request.path.startswith('/api/report-template/')):return
        if not request.headers.get('Authorization','').startswith('Bearer '):return
        try:upstream('/rest/v1/rpc/orcs_manage_users',{'p_action':'me'})
        except PermissionError:return jsonify(error='Your account is blocked or unapproved. Contact the owner.'),401
        except Exception:return jsonify(error='Could not verify account access. Please retry.'),503
