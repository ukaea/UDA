classdef Client < handle
    properties (Dependent)
        % PORT is the UDA server port. It is process-wide: it is stored in
        % PyUDA, so it is shared by every matpyuda.Client and pyuda client in
        % the MATLAB Python process.
        port
        % SERVER is the UDA server host name. It is process-wide in the same
        % way as PORT.
        server
    end

    properties (SetAccess = private)
        python_client
    end

    methods
        function obj = Client(python_client)
            if nargin == 0
                obj.python_client = py.pyuda.matlab.Client();
            else
                obj.python_client = python_client;
            end
        end

        function value = get.port(obj)
            value = int32(obj.python_client.get_port());
        end

        function set.port(obj, number)
            obj.python_client.set_port(int32(number));
        end

        function value = get.server(obj)
            value = string(obj.python_client.get_server());
        end

        function set.server(obj, address)
            obj.python_client.set_server(string(address));
        end

        function value = get_property(obj, name)
            value = matpyuda.get_attribute_value(obj.python_client.get_property(string(name)));
        end

        function set_property(obj, name, value)
            obj.python_client.set_property(string(name), ...
                matpyuda.to_python_scalar(value));
        end

        function reset_connection(obj)
            obj.python_client.reset_connection();
        end

        function result = convert_pyuda_obj_to_matlab_type(obj, pyobj)
            if isa(pyobj, 'py.pyuda._signal.Signal')
                result = matpyuda.get_signal(pyobj);
            elseif isa(pyobj, 'py.pyuda._structured.StructuredData')
                result = matpyuda.get_structured_data(pyobj);
            elseif isa(pyobj, 'py.pyuda._string.String')
                result = string(pyobj.str);
            elseif isa(pyobj, 'py.pyuda._video.Video')
                result = matpyuda.get_video_data(pyobj);
            else
                error("matpyuda:UnsupportedResult", ...
                    "Unsupported pyuda result type: %s", class(pyobj));
            end
        end

        function result = get(obj, signal, source)
            if nargin < 3
                source = "";
            end
            pyobj = obj.python_client.get(string(signal), string(source));
            result = obj.convert_pyuda_obj_to_matlab_type(pyobj);
        end

        function result = get_batch(obj, signals, sources)
            signals = batch_strings(signals);
            if nargin < 3
                sources = "";
            end
            sources = batch_strings(sources);
            if ~isscalar(sources) && numel(signals) ~= numel(sources)
                error("matpyuda:BatchLengthMismatch", ...
                    "Supply one source for the batch or one source per signal.");
            end
            if isscalar(sources)
                python_sources = py.str(sources);
            else
                python_sources = python_list(sources);
            end
            pyobj = obj.python_client.get_matlab_batch(python_list(signals), python_sources);
            n_signals = length(pyobj);
            result = cell(1, n_signals);
            for i = 1:n_signals
                result{i} = obj.convert_pyuda_obj_to_matlab_type(pyobj{i});
            end
        end

        function result = get_text(obj, file)
            pyobj = obj.python_client.get_text(string(file));
            result = string(pyobj);
        end

        function get_file(obj, file, output_path)
            obj.python_client.get_file(string(file), string(output_path));
        end

    end
end

function values = batch_strings(values)
    values = string(values);
    if (~isempty(values) && ~isvector(values)) || any(ismissing(values(:)))
        error("matpyuda:InvalidBatchArgument", ...
            "Batch arguments must be vectors or scalars with no missing values.");
    end
end

function result = python_list(values)
    result = py.list();
    for index = 1:numel(values)
        result.append(py.str(values(index)));
    end
end
