const electron = require("electron");
const app = electron.app;
const BrowserWindow = electron.BrowserWindow;
const protocol = electron.protocol;
const http = require("http");
const url = require("url");
const contentType = require("content-type");
const evilscan = require("evilscan");
const fs = require("fs");
const mime = require("mime-types");
const querystring = require("querystring");
const ip = require("ip");
const serialport = require("./jserialport");

const tDiskFakeName = "tdisk-host-fake-name";

let configWindow;
let mainWindow;

app.on('ready', function()
{
	createConfigWindow(function(configuration){
		console.log("Starting main window");
		setupTDiskProtocol(configuration);
		createTDiskWindow();
	});
});

app.on('window-all-closed', function () {
	app.quit();
});

var HttpHandler = function(hostname, port){
	this.hostname = hostname;
	this.port = port;
}

HttpHandler.prototype.send = function(request, callback, timeout){
	request.hostname = this.hostname;
	request.port = this.port;

	var thisPtr = this;
	var r = http.request(request, function(resp){
		var str = "";
		resp.on('data', function(chunk){
			str += chunk;
		});
		resp.on('end', function () {
			var content = "text/html";
			try {
				var content = contentType.parse(resp.headers["content-type"]).type;
			} catch (e) {
				console.log("Warning: No content type available for request " + request.path);
			}
			callback(null, { mimeType: content, data: str });
		});
	});

	r.on("error", function(e){
		callback("Problem with request: " + e.message, null);
	});

	if(timeout != null){
		r.on('socket', function (socket) {
			socket.setTimeout(timeout);
			socket.on('timeout', function() {
				console.log("Request to " + thisPtr.hostname + " timed out");
				r.abort();
			});
			socket.on("error", function(error){
				console.log("Socket error " + error);
			})
		});
	}

	r.end();
}

var SerialHandler = function(port){
	this.port = port;
	this.fd = new serialport.SerialPort(this.port);
}

SerialHandler.prototype.send = function(request, callback, timeout){
	this.fd.request(request.path, function(error, response){
		var mimeType = "text/html";

		try {
			if(!request.path.endsWith("/"))
				mimeType = mime.lookup(request.path);
		} catch (e){}
		callback(error, { mimeType: mimeType, data: response });
	}, timeout);
}

function setupTDiskProtocol(configuration){
	var handler;
	
	if(configuration.communication == "Network"){
		handler = new HttpHandler(configuration.ip, configuration.port);
	}else if(configuration.communication == "USB"){
		handler = new SerialHandler(configuration.port);
	}

	protocol.interceptStringProtocol('http', function(request, callback){
		var parsed = url.parse(request.url);
		if(parsed.hostname == tDiskFakeName){
			handler.send(parsed, function(error, response){
				if(error != null)console.log("Error passing through HTTP request: " + error);
				callback(response);
			});
		}else{
			var r = http.request(parsed, function(response){
				var str = '';

				response.on('data', function (chunk) {
					str += chunk;
				});

				response.on('end', function () {
					var content = contentType.parse(r.res.headers["content-type"]);
					callback({ mimeType: content.type, data: str });
				});
			});
			
			r.on('error', function(error){
				console.log("Problem with request: " + error.message);
			});
			
			r.end();
		}
	});
}

function createTDiskWindow(){
	mainWindow = new BrowserWindow({width: 800, height: 600, icon: __dirname + '/resources/icon.ico'});
	mainWindow.setMenuBarVisibility(false);
	mainWindow.loadURL("http://"+tDiskFakeName);
	mainWindow.on('closed', function () {
		mainWindow = null;
	});

	mainWindow.on("ready", function(){
		mainWindow.webcontents.openDevTools();
	});
}

function createConfigWindow(finishedCallback){
	protocol.registerStringProtocol('config', function(request, callback){
		var parsed = url.parse(request.url);
		if(parsed.path.startsWith("/request")){
			var query;
			if(parsed.query instanceof Object)query = parsed.query;
			else query = querystring.parse(parsed.query);
			console.log(query);
			switch(query["type"]){
			case "find_tdisks":
				findTDisks(function(tdisks){
					callback({ data: JSON.stringify(tdisks) });
				}, query["connection"]);
				break;
			case "tdisk_selected":
				finishedCallback({
					communication: query.communication,
					hostname: query.name,
					ip: query.ip,
					port: query.port
				});
				callback({ data: "" });
				configWindow.close();
				break;
			default:
				callback({ data: "Unknown query " + query["type"] });
				break;
			}
		}else{
			file = __dirname + '/resources/config' + parsed.path;
			fs.readFile(file, "utf8", function(error, data){
				if(error != null)console.log(error);
				callback({ mimeType: mime.lookup(file), data: data });
			});
		}
	});

	configWindow = new BrowserWindow({width: 800, height: 600, icon: __dirname + '/resources/icon.ico'});
	configWindow.setMenuBarVisibility(false);
	configWindow.loadURL("config://cfg/index.html");
	configWindow.on('closed', function () {
		configWindow = null;
	});
}

function findTDisks(callback, connection){
	if(connection == null)connection = "all";

	var missing = 0;
	var tdisks = [];
	
	var decrementMissing = function(){
		missing--;
		console.log("Scan object completed, " + missing + " remaining");
		if(missing == 0)
		{
			console.log("Scan completed");
			callback(tdisks);
		}
	}

	var baseAddress = ip.mask(ip.address(), '255.255.255.0');
	
	var options = {
		target: baseAddress+"/24",
		port: "80,8080",
		status: "O"
	};

	if(connection != "usb")
	{
		var scanner = new evilscan(options);
		missing++;
		 
		scanner.on('result',function(data) {
			missing++;

			var client = new HttpHandler(data.ip, data.port);
			client.send({
				host: data.ip,
				port: data.port,
				path: "/request/control/get_tdisk_name"
			}, function(error, response){
				if(error != null){
					decrementMissing();
					return;
				}

				var name = null;
				try {
					name = JSON.parse(response.data);
				} catch(e) {
					decrementMissing();
					return;
				}

				console.log("tDisk found: " + name);
				tdisks.push({
					communication: "Network",
					port: data.port,
					ip: data.ip,
					name: name
				});
				decrementMissing();
			}, 1000);
		});
		 
		scanner.on('error',function(error) {
			console.log(error);
		});
		 
		scanner.on('done',function() {
			decrementMissing();
		});

		scanner.run();
	}

	if(connection != "network")
	{
		missing++;
		serialport.list(function(error, ports){
			if(error != null)console.log("Error listing serial ports: "+error);
			missing += ports.length;
			console.log(ports.length + " serial ports");
			ports.forEach(function(p){
				var port = new SerialHandler(p.comName);
				port.send({
					path: "/request/control/get_tdisk_name"
				}, function(error, response) {
					if(error != null){
						console.log("Error writing to " + p.comName + ": " + error);
						decrementMissing();
						return;
					}

					console.log("Serial port response from " + p.comName + ": " + response.data);

					var name = null;
					try {
						name = JSON.parse(response.data);
					} catch (error) {
						decrementMissing();
						return;
					}

					console.log("tDisk found: " + name);
					tdisks.push({
						communication: "USB",
						port: p.name,
						ip: p.name,
						name: name
					});

					decrementMissing();
				}, 1000);
			});
			decrementMissing();
		});
	}
}
