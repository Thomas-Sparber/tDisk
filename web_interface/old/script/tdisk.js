var globalMenu;
var menuItems = [
	{ key: "home",		name: "Home" },
	{ key: "tdisks",	name: "tDisks" }
];

var diskColors = [
	{ r: 255, g:   0, b:   0 },
	{ r:   0, g: 255, b:   0 },
	{ r:   0, g:   0, b: 255 },
	{ r: 255, g: 255, b:   0 },
	{ r: 255, g:   0, b: 255 },
	{ r:   0, g: 255, b: 255 },
	{ r:   0, g:   0, b:   0 },
	{ r: 255, g: 255, b: 255 }
];

var MenuItem = React.createClass({
	render: function(){
		return (<li onClick={this.props.onClick}>{this.props.name}</li>);
	}
});

var MainMenu = React.createClass({
	menuChanged: function(item, data){
		var content;
		switch(item.key){
		case "home":
			content = <HomePanel menuChanged={this.menuChanged} />;
			break;
		case "tdisks":
			content = <TDisksPanel menuChanged={this.menuChanged} />;
			break;
		case "tdisk":
			content = <TDiskDetails menuChanged={this.menuChanged} disk={data.disk} />;
			break;
		default:
			content = <InvalidContent text={"Menu error: " + item.key + " is not a valid menu"} />;
			break;
		}
		this.props.onChange(content);
	},

	render: function(){
		var menus = [];
		menuItems.forEach(function(menuItem){
			menus.push(
				<MenuItem
					key={menuItem.key}
					name={menuItem.name}
					content={menuItem.content}
					onClick={this.menuChanged.bind(this, menuItem)} />
			);
		}.bind(this));

		return (
			<ul id="menu">
				{menus}
			</ul>
		);
	}
});

var TDisk = React.createClass({
	selected: function(){
		this.props.onClick(this.props.name);
	},

	getInitialState: function(){
		return {
			sectors: [],
			max_access: 0,
			min_access: 0
		};
	},

	componentDidMount: function(){
		var request = null;
		var data = {};
		switch(this.props.type){
		case "menu":
			break;
		case "access_count":
			request = "get_tdisk_sectors";
			data.get = {
				disk: this.props.name
			}
			break;
		case "ordered_access_count":
			request = "get_tdisk_sectors";
			data.get = {
				disk: this.props.name
			}
			break;
		case "disk_distribution":
			request = "get_tdisk_sectors";
			data.get = {
				disk: this.props.name
			}
			break;
		}

		if(request != null){
			RequestHandler.get(request, data.get, function(result){
				console.log(result.sectors.length + " sectors received");
				if(this.isMounted()){
					this.setState({
						sectors: result.sectors,
						max_access: result.max_access,
						min_access: result.min_access
					});
				}
			}.bind(this));
		}
	},

	drawAccessCount: function(){
		var canvas = this.refs["canvas"];
		var ctx = canvas.getContext("2d");
		var w = canvas.scrollWidth;
		var h = canvas.scrollHeight;
		var sectors_count = this.state.sectors.length;
		var min_access = this.state.min_access;
		var max_access = this.state.max_access;

		for(var i = this.state.sectors.length-1; i >= 0; i--){
			var sector = this.state.sectors[i];
			var color = (sector.disk == 0) ? {
				r: 128,
				g: 128,
				b:128
			} : {
				r: Math.floor((sector.access_count-min_access) * 255 / (max_access-min_access)),
				g: 0,
				b: 0
			};

			ctx.fillStyle = "rgb("+color.r+", "+color.g+", "+color.b+")";
			var rect_x = sector.logical_sector*w/sectors_count;
			var rect_w = Math.ceil(w/sectors_count) + 1;
			ctx.fillRect(rect_x, 0, rect_w, h);
		}
	},

	drawOrderedAccessCount: function(){
		var canvas = this.refs["canvas"];
		var ctx = canvas.getContext("2d");
		var w = canvas.scrollWidth;
		var h = canvas.scrollHeight;
		var sectors_count = this.state.sectors.length;
		var min_access = this.state.min_access;
		var max_access = this.state.max_access;
		ctx.lineWidth = 2;

		for(var i = this.state.sectors.length-1; i >= 0; i--){
			var sector = this.state.sectors[i];
			var color = (sector.disk == 0) ? {
				r: 128,
				g: 128,
				b:128
			} : {
				r: Math.floor((sector.access_count-min_access) * 255 / (max_access-min_access)),
				g: 0,
				b: 0
			};

			ctx.fillStyle = "rgb("+color.r+", "+color.g+", "+color.b+")";
			var rect_x = sector.access_sorted_index*w/sectors_count;
			var rect_w = Math.ceil(w/sectors_count) + 1;
			ctx.fillRect(rect_x, 0, rect_w, h);
		}
	},

	drawDiskDistribution: function(){
		var canvas = this.refs["canvas"];
		var ctx = canvas.getContext("2d");
		var w = canvas.scrollWidth;
		var h = canvas.scrollHeight;
		var sectors_count = this.state.sectors.length;
		var min_access = this.state.min_access;
		var max_access = this.state.max_access;

		this.state.sectors.forEach(function(sector){
			var color = (sector.disk == 0) ? {
				r: 128,
				g: 128,
				b:128
			} : {
				r: diskColors[sector.disk-1].r,
				g: diskColors[sector.disk-1].g,
				b: diskColors[sector.disk-1].b
			};

			ctx.fillStyle = "rgb("+color.r+", "+color.g+", "+color.b+")";
			var rect_x = sector.logical_sector*w/sectors_count;
			var rect_w = Math.ceil(w/sectors_count) + 1;
			ctx.fillRect(rect_x, 0, rect_w, h);
		});
	},

	render: function(){
		var component;
		switch(this.props.type)
		{
		case "menu":
			component = (
				<p onClick={this.selected}>{this.props.name}</p>
			);
			break;
		case "access_count":
			component = (
				<canvas ref="canvas" width="1000" height="50" />
			);
			break;
		case "ordered_access_count":
			component = (
				<canvas ref="canvas" width="1000" height="50" />
			);
			break;
		case "disk_distribution":
			component = (
				<canvas ref="canvas" width="1000" height="50" />
			);
			break;
		}
		return component;
	},

	componentDidUpdate: function(prevProps, prevState){
		switch(this.props.type)
		{
		case "access_count":
			this.drawAccessCount();
			break;
		case "ordered_access_count":
			this.drawOrderedAccessCount();
			break;
		case "disk_distribution":
			this.drawDiskDistribution();
			break;
		}
	}
});

var TDiskLegendEntry = React.createClass({
	render : function(){
		var color = "rgb("+this.props.color.r+", "+this.props.color.g+", "+this.props.color.b+")";
		var style = { backgroundColor: color };

		return (
			<div><div className="legend-color" style={style}> </div>{this.props.text}</div>
		);
	}
});

var TDiskLegend = React.createClass({
	getInitialState: function(){
		return {
			sectors: [],
			max_access: 0,
			min_access: 0
		};
	},

	componentDidMount: function(){
		var request = null;
		var data = {};
		switch(this.props.type){
		case "access_count":
			request = "get_tdisk_sectors";
			data.get = {
				disk: this.props.name
			}
			break;
		case "ordered_access_count":
			request = "get_tdisk_sectors";
			data.get = {
				disk: this.props.name
			}
			break;
		case "disk_distribution":
			request = "get_tdisk_sectors";
			data.get = {
				disk: this.props.name
			}
			break;
		}

		if(request != null){
			RequestHandler.get(request, data.get, function(result){
				console.log(result.sectors.length + " sectors received");
				if(this.isMounted()){
					this.setState({
						sectors: result.sectors,
						max_access: result.max_access,
						min_access: result.min_access
					});
				}
			}.bind(this));
		}
	},

	render: function(){
		var component;
		switch(this.props.type)
		{
		case "access_count":
			var style1 = { backgroundColor: "#000000" };
			var style2 = { backgroundColor: "#FF0000" };
			component = (
				<div>
					<TDiskLegendEntry color={{ r:   0, g: 0, b: 0}} text={this.state.min_access} />
					<TDiskLegendEntry color={{ r: 255, g: 0, b: 0}} text={this.state.max_access} />
				</div>
			);
			break;
		case "ordered_access_count":
			var style1 = { backgroundColor: "#000000" };
			var style2 = { backgroundColor: "#FF0000" };
			component = (
				<div>
					<TDiskLegendEntry color={{ r:   0, g: 0, b: 0}} text={this.state.min_access} />
					<TDiskLegendEntry color={{ r: 255, g: 0, b: 0}} text={this.state.max_access} />
				</div>
			);
			break;
		case "disk_distribution":
			var diskLegend = [];
			this.state.sectors.forEach(function(sector){
				if(diskLegend.length <= sector.disk-1){
					diskLegend.push(
						<TDiskLegendEntry key={sector.disk-1} color={diskColors[sector.disk-1]} text={"Disk " + sector.disk} />
					);
				}
			}.bind(this));
			component = (
				<div>
					{diskLegend}
				</div>
			);
			break;
		}
		return component;
	}
});

var TDiskList = React.createClass({
	diskSelected: function(disk){
		this.props.onChange(disk);
	},

	getInitialState: function(){
		return {
			disks: []
		};
	},

	componentDidMount: function(){
		$.get("backend.php?request=list_tdisks", function(result) {
			if(this.isMounted()){
				this.setState({
					disks: result
				});
			}
		}.bind(this), "json");
	},

	render: function(){
		var disks = [];
		this.state.disks.forEach(function(disk){
			disks.push(
				<TDisk key={disk} name={disk} type="menu" onClick={this.diskSelected} />
			);
		}.bind(this));
		return (
			<div>
				{disks}
			</div>
		);
	}
});

var TDiskDeviceStatistics = React.createClass({
	render: function(){
		var color = "rgb("+diskColors[this.props.device.disk-1].r+", "+diskColors[this.props.device.disk-1].g+", "+diskColors[this.props.device.disk-1].b+")";
		var properties = [];
		for(var prop in this.props.device){
			var value = this.props.device[prop];
			properties.push(
				<tr key={prop}><th>{prop}</th><td>{value}</td></tr>
			);
		}
		return (
			<table className="internal_device" style={{ border: "10px solid " + color }}>
				<tbody>
					{properties}
				</tbody>
			</table>
		);
	}
});

var TDiskAllDeviceStatistics = React.createClass({
	getInitialState: function(){
		return {
			disks: []
		};
	},

	componentDidMount: function(){
		$.get("backend.php?request=get_tdisk_device_information", { disk: this.props.disk }, function(result) {
			if(this.isMounted()){
				this.setState({
					disks: result
				});
			}
		}.bind(this), "json");
	},

	render: function(){
		var devices = [];
		this.state.disks.forEach(function(disk){
			devices.push(
				<TDiskDeviceStatistics key={disk.disk} disk={this.props.disk} device={disk} />
			);
		}.bind(this));
		return (
			<div>
				{devices}
			</div>
		);
	}
});

var Details = React.createClass({
	getInitialState: function(){
		return {
			content: <HomePanel />
		};
	},

	setContent: function(c){
		this.setState({
			content: c
		});
	},

	render: function(){
		return (<div>{this.state.content}</div>);
	}
});

var InvalidContent = React.createClass({
	render: function(){
		return (
			<div>
				<h2>Error</h2>
				<p className="error">{this.props.text}</p>
			</div>
		)
	}
});

var HomePanel = React.createClass({
	render: function(){
		return (
			<h2>tDisk control center</h2>
		);
	}
});

var TDisksPanel = React.createClass({
	selectDisk: function(disk){
		this.props.menuChanged({ key: "tdisk" }, { disk: disk });
	},

	render: function(){
		return (
			<div>
				<h2>tDisk list</h2>
				<TDiskList onChange={this.selectDisk} />
			</div>
		);
	}
});

var TDiskDetails = React.createClass({
	render: function(){
		return (
			<div>
				<h2>tDisk details for disk {this.props.disk}</h2>
				<h3>Disk access count</h3>
				<TDisk name={this.props.disk} type="access_count" />
				<TDiskLegend name={this.props.disk} type="access_count" />
				<h3>Ordered disk access count</h3>
				<TDisk name={this.props.disk} type="ordered_access_count" />
				<TDiskLegend name={this.props.disk} type="ordered_access_count" />
				<h3>Sector distribution</h3>
				<TDisk name={this.props.disk} type="disk_distribution" />
				<TDiskLegend name={this.props.disk} type="disk_distribution" />
				<h3>Internal devices</h3>
				<TDiskAllDeviceStatistics disk={this.props.disk} />
			</div>
		);
	}
});

var MainPanel = React.createClass({
	contentChanged: function(content){
		this.refs["details"].setContent(content);
	},

	render: function(){
		globalMenu = <MainMenu onChange={this.contentChanged}/>;
		return (
			<div id="main-form">
				{globalMenu}
				<Details ref="details" />
			</div>
		);
	}
});
 
ReactDOM.render(
	<MainPanel />,
	document.getElementById('container')
);

var RequestHandler = {
	refreshTime: 10000,
	buffer: [],

	createRequestString: function(request, get){
		return request + JSON.stringify(get);
	},

	getTimeDiff: function(str){
		var d = new Date();
		var seconds = d.getTime();

		var old = (this.buffer[str] != null) ? this.buffer[str].timestamp : 0;
		return seconds-old;
	},

	get: function(request, get, callback){
		var d = new Date();
		var seconds = d.getTime();
		var str = this.createRequestString(request, get);
		if(this.getTimeDiff(str) < this.refreshTime && this.buffer[str].response != null){
			callback(this.buffer[str].response);
			return;
		}

		if(this.buffer[str] == null){
			//OK, we're doing the first request...
			this.buffer[str] = {
				timestamp: seconds,
				response: null
			};
		}else if(this.buffer[str].response == null){
			//Someone else did a request but didn't get an answer yet. Waiting for that answer...
			var wait_for_answer = function(){
				if(this.buffer[str].response != null){
					callback(this.buffer[str].response);
				}else{
					//Check every x ms
					setTimeout(wait_for_answer, 100);
				}
			}.bind(this);

			setTimeout(wait_for_answer, 100);
			return;
		}else{
			this.buffer[str] = {
				timestamp: seconds,
				response: null
			};
		}

		$.get("backend.php?request="+request, get, function(result) {
			this.buffer[str].timestamp = seconds;
			this.buffer[str].response = result;

			callback(result);
		}.bind(this), "json");
	}
};
